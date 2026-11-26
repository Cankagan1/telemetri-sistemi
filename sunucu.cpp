// sunucu.cpp
// Telemetri sunucusu: birden fazla sensörden TCP ile gelen radar ölçümlerini
// alır, her sensör için çoklu hedef izleyiciyi çalıştırır ve sensörlerin
// izlerini birleştirir (sensör birleştirme).
//
// Mimari (üretici-tüketici):
//
//   sensör 1 --TCP--> [okuyucu thread 1] --+
//   sensör 2 --TCP--> [okuyucu thread 2] --+--> [sınırlı kuyruk] --> [işleyici thread]
//   sensör 3 --TCP--> [okuyucu thread 3] --+                         izleme + birleştirme
//
//   - Ana thread bağlantıları kabul eder, her bağlantı için bir okuyucu thread açar.
//   - Okuyucular satırları çözüp kuyruğa koyar. Kuyruk doluysa okuyucu bekler
//     (geri basınç): hızlı sensör, yavaş sunucuyu bellek taşırarak çökertemez.
//   - Tek bir işleyici thread kuyruktan alıp izleyicileri çalıştırır. İzleyiciler
//     sadece bu thread'den kullanıldığı için kilitlemeye gerek kalmaz.
//
// Kullanım:
//   ./sunucu --port 5000 --sensor-sayisi 3 --cikti ./cikti
// Sunucu, beklenen sayıda sensör bağlanıp hepsi ayrıldıktan sonra kapanır.

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cmath>
#include <deque>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <mutex>
#include <numeric>
#include <string>
#include <thread>
#include <vector>

#include "izleyici.hpp"
#include "protokol.hpp"

using Saat = std::chrono::steady_clock;

namespace {

struct Ayarlar {
    int port = 5000;
    int beklenen_sensor = 3;
    std::string cikti = "./cikti";
    int zaman_asimi_sn = 60;     // hiç sensör gelmezse bu süreden sonra kapan
    size_t kuyruk_kapasitesi = 1024;
    double birlestirme_mesafesi = 10.0;  // iki sensörün izi bu kadar yakınsa aynı hedef
};

Ayarlar argumanlariOku(int argc, char** argv) {
    Ayarlar a;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--port") a.port = std::stoi(v);
        else if (k == "--sensor-sayisi") a.beklenen_sensor = std::stoi(v);
        else if (k == "--cikti") a.cikti = v;
        else if (k == "--zaman-asimi") a.zaman_asimi_sn = std::stoi(v);
        else if (k == "--kuyruk") a.kuyruk_kapasitesi = static_cast<size_t>(std::stoul(v));
        else std::cerr << "Bilinmeyen argüman: " << k << "\n";
    }
    return a;
}

// --- Kuyruk ------------------------------------------------------------------

struct Is {
    Cerceve cerceve;
    Saat::time_point alinma;  // sunucunun çerçeveyi aldığı an (gecikme ölçümü için)
};

// Sınırlı kapasiteli, thread-safe kuyruk (mutex + condition_variable).
class SinirliKuyruk {
public:
    explicit SinirliKuyruk(size_t kapasite) : kapasite_(kapasite) {}

    // Kuyruk doluysa yer açılana kadar bekler. Kuyruk kapatıldıysa false döner.
    bool ekle(Is is) {
        std::unique_lock<std::mutex> kilit(m_);
        yer_var_.wait(kilit, [&] { return q_.size() < kapasite_ || kapali_; });
        if (kapali_) return false;
        q_.push_back(std::move(is));
        tepe_ = std::max(tepe_, q_.size());
        is_var_.notify_one();
        return true;
    }

    // İş gelene kadar bekler. Kuyruk kapalı VE boşsa false döner.
    bool al(Is& cikis) {
        std::unique_lock<std::mutex> kilit(m_);
        is_var_.wait(kilit, [&] { return !q_.empty() || kapali_; });
        if (q_.empty()) return false;
        cikis = std::move(q_.front());
        q_.pop_front();
        yer_var_.notify_one();
        return true;
    }

    void kapat() {
        std::lock_guard<std::mutex> kilit(m_);
        kapali_ = true;
        is_var_.notify_all();
        yer_var_.notify_all();
    }

    size_t tepeDoluluk() {
        std::lock_guard<std::mutex> kilit(m_);
        return tepe_;
    }

private:
    std::mutex m_;
    std::condition_variable is_var_, yer_var_;
    std::deque<Is> q_;
    size_t kapasite_;
    size_t tepe_ = 0;
    bool kapali_ = false;
};

// --- Sayaçlar ----------------------------------------------------------------

struct Sayaclar {
    std::atomic<long> alinan_cerceve{0};
    std::atomic<long> gecersiz_satir{0};
    std::atomic<int> kabul_edilen{0};
    std::atomic<int> aktif{0};
    std::atomic<bool> bitti{false};
};

// --- Bağlantı okuyucu (üretici) ------------------------------------------------

void baglantiOku(int fd, SinirliKuyruk& kuyruk, Sayaclar& say, int beklenen) {
    std::string tampon;  // henüz tam satır olmamış veri burada birikir
    char blok[4096];

    while (true) {
        ssize_t n = recv(fd, blok, sizeof(blok), 0);
        if (n <= 0) break;  // 0: karşı taraf kapattı, <0: hata
        tampon.append(blok, static_cast<size_t>(n));

        size_t konum;
        while ((konum = tampon.find('\n')) != std::string::npos) {
            std::string satir = tampon.substr(0, konum);
            tampon.erase(0, konum + 1);
            if (!satir.empty() && satir.back() == '\r') satir.pop_back();
            if (satir.empty()) continue;

            CozulenSatir c = satirCoz(satir);
            if (c.tur == SatirTuru::CERCEVE) {
                say.alinan_cerceve++;
                kuyruk.ekle({std::move(c.cerceve), Saat::now()});
            } else if (c.tur == SatirTuru::GECERSIZ) {
                say.gecersiz_satir++;
            }
            // BYE: ayrı bir işlem gerekmiyor, bağlantı zaten kapanacak.
        }

        // Satır sonu olmadan sonsuz veri yollayan bozuk istemciye karşı koruma.
        if (tampon.size() > (1u << 20)) {
            say.gecersiz_satir++;
            break;
        }
    }
    close(fd);

    say.aktif--;
    if (say.kabul_edilen >= beklenen && say.aktif == 0) say.bitti = true;
}

// --- Sensör birleştirme ----------------------------------------------------------

struct Nokta {
    int sensor;
    double x, y;
};

struct BirlesikNokta {
    double x, y;
    int sensor_sayisi;
};

// Farklı sensörlerin aynı hedef için ürettiği izleri tek noktada toplar:
// birbirine yakın (ve farklı sensörlerden gelen) noktaların ortalamasını alır.
// Bağımsız gürültülü N tahminin ortalaması, tek tahminden daha doğrudur.
std::vector<BirlesikNokta> birlestir(const std::vector<Nokta>& noktalar, double esik) {
    std::vector<BirlesikNokta> sonuc;
    std::vector<bool> kullanildi(noktalar.size(), false);

    for (size_t i = 0; i < noktalar.size(); ++i) {
        if (kullanildi[i]) continue;
        kullanildi[i] = true;
        std::vector<size_t> grup = {i};

        for (size_t j = i + 1; j < noktalar.size(); ++j) {
            if (kullanildi[j]) continue;
            bool ayni_sensor = false;
            for (size_t g : grup)
                if (noktalar[g].sensor == noktalar[j].sensor) ayni_sensor = true;
            if (ayni_sensor) continue;  // aynı sensörün iki izi aynı hedef olamaz

            double dx = noktalar[j].x - noktalar[i].x, dy = noktalar[j].y - noktalar[i].y;
            if (std::sqrt(dx * dx + dy * dy) <= esik) {
                kullanildi[j] = true;
                grup.push_back(j);
            }
        }

        double sx = 0, sy = 0;
        for (size_t g : grup) {
            sx += noktalar[g].x;
            sy += noktalar[g].y;
        }
        sonuc.push_back({sx / grup.size(), sy / grup.size(), static_cast<int>(grup.size())});
    }
    return sonuc;
}

// --- İşleyici (tüketici) ---------------------------------------------------------

struct Metrikler {
    std::vector<double> gecikme_ms;  // çerçevenin alınmasından işlenmesinin bitmesine kadar
    long islenen_cerceve = 0;
    Saat::time_point ilk_is, son_is;
    bool ilk_var = false;
};

void isleyici(SinirliKuyruk& kuyruk, const Ayarlar& ayar, Metrikler& met) {
    std::ofstream f_iz(ayar.cikti + "/sunucu_izler.csv");
    std::ofstream f_bir(ayar.cikti + "/birlesik.csv");
    f_iz << "adim,sensor_id,iz_id,x,y\n" << std::fixed << std::setprecision(3);
    f_bir << "adim,x,y,sensor_sayisi\n" << std::fixed << std::setprecision(3);

    IzParametreleri ip;  // varsayılanlar simülasyonla uyumlu (sigma = 3)
    std::map<int, CokluHedefIzleyici> izleyiciler;                // sensör -> izleyici
    std::map<int, std::map<int, std::vector<Nokta>>> bekleyen;    // adım -> sensör -> izler

    auto birlesikYaz = [&](int adim, const std::map<int, std::vector<Nokta>>& sensorler) {
        std::vector<Nokta> hepsi;
        for (const auto& kv : sensorler) hepsi.insert(hepsi.end(), kv.second.begin(), kv.second.end());
        for (const auto& b : birlestir(hepsi, ayar.birlestirme_mesafesi))
            f_bir << adim << "," << b.x << "," << b.y << "," << b.sensor_sayisi << "\n";
    };

    Is is;
    while (kuyruk.al(is)) {
        if (!met.ilk_var) {
            met.ilk_is = Saat::now();
            met.ilk_var = true;
        }
        const int sid = is.cerceve.sensor_id;
        const int adim = is.cerceve.adim;

        auto it = izleyiciler.try_emplace(sid, ip).first;
        it->second.adim(is.cerceve.olcumler);

        std::vector<Nokta> noktalar;
        for (const auto& iz : it->second.onayliIzler()) {
            f_iz << adim << "," << sid << "," << iz.id << "," << iz.x(0, 0) << "," << iz.x(1, 0) << "\n";
            noktalar.push_back({sid, iz.x(0, 0), iz.x(1, 0)});
        }

        // Aynı adımın verisi tüm sensörlerden gelince birleştir.
        auto& adim_kaydi = bekleyen[adim];
        adim_kaydi[sid] = std::move(noktalar);
        if (static_cast<int>(adim_kaydi.size()) >= ayar.beklenen_sensor) {
            birlesikYaz(adim, adim_kaydi);
            bekleyen.erase(adim);
        }

        met.son_is = Saat::now();
        met.islenen_cerceve++;
        met.gecikme_ms.push_back(
            std::chrono::duration<double, std::milli>(met.son_is - is.alinma).count());
    }

    // Eksik kalan adımlar (bir sensör düştüyse): eldeki verilerle birleştir.
    for (const auto& kv : bekleyen) birlesikYaz(kv.first, kv.second);
}

double yuzdelik(std::vector<double> v, double p) {
    if (v.empty()) return 0.0;
    std::sort(v.begin(), v.end());
    size_t idx = static_cast<size_t>(p * (v.size() - 1));
    return v[idx];
}

}  // namespace

int main(int argc, char** argv) {
    Ayarlar ayar = argumanlariOku(argc, argv);
    std::filesystem::create_directories(ayar.cikti);

    // --- Dinleme soketi ---
    int dinle = socket(AF_INET, SOCK_STREAM, 0);
    if (dinle < 0) {
        std::cerr << "Soket oluşturulamadı\n";
        return 1;
    }
    int bir = 1;
    setsockopt(dinle, SOL_SOCKET, SO_REUSEADDR, &bir, sizeof(bir));  // portu hemen yeniden kullanabil

    sockaddr_in adres{};
    adres.sin_family = AF_INET;
    adres.sin_addr.s_addr = INADDR_ANY;
    adres.sin_port = htons(static_cast<uint16_t>(ayar.port));
    if (bind(dinle, reinterpret_cast<sockaddr*>(&adres), sizeof(adres)) < 0 || listen(dinle, 16) < 0) {
        std::cerr << "Port " << ayar.port << " dinlenemedi (başka bir program kullanıyor olabilir)\n";
        return 1;
    }
    std::cout << "[sunucu] port " << ayar.port << " dinleniyor, " << ayar.beklenen_sensor
              << " sensör bekleniyor\n";

    SinirliKuyruk kuyruk(ayar.kuyruk_kapasitesi);
    Sayaclar say;
    Metrikler met;
    std::thread isleyici_thread(isleyici, std::ref(kuyruk), std::cref(ayar), std::ref(met));
    std::vector<std::thread> okuyucular;

    // --- Bağlantıları kabul et ---
    auto baslangic = Saat::now();
    while (!say.bitti) {
        fd_set kume;
        FD_ZERO(&kume);
        FD_SET(dinle, &kume);
        timeval bekleme{0, 200000};  // 200 ms: bitti bayrağını düzenli kontrol edebilmek için
        int r = select(dinle + 1, &kume, nullptr, nullptr, &bekleme);

        if (r > 0) {
            int fd = accept(dinle, nullptr, nullptr);
            if (fd >= 0) {
                say.kabul_edilen++;
                say.aktif++;
                std::cout << "[sunucu] sensör bağlandı (" << say.kabul_edilen << "/"
                          << ayar.beklenen_sensor << ")\n";
                okuyucular.emplace_back(baglantiOku, fd, std::ref(kuyruk), std::ref(say),
                                        ayar.beklenen_sensor);
            }
        }
        double gecen = std::chrono::duration<double>(Saat::now() - baslangic).count();
        if (say.aktif == 0 && gecen > ayar.zaman_asimi_sn) {
            std::cout << "[sunucu] zaman aşımı: yeterli sensör bağlanmadı\n";
            break;
        }
    }

    for (auto& t : okuyucular) t.join();
    kuyruk.kapat();
    isleyici_thread.join();
    close(dinle);

    // --- Özet ---
    double sure = met.ilk_var ? std::chrono::duration<double>(met.son_is - met.ilk_is).count() : 0.0;
    std::cout << std::fixed << std::setprecision(2);
    std::cout << "\n=== Sunucu Özeti ===\n";
    std::cout << "Bağlanan sensör sayısı:   " << say.kabul_edilen << "\n";
    std::cout << "İşlenen çerçeve:          " << met.islenen_cerceve << "\n";
    std::cout << "Geçersiz satır:           " << say.gecersiz_satir << "\n";
    std::cout << "İşleme süresi:            " << sure << " sn\n";
    if (sure > 0) std::cout << "Verim:                    " << met.islenen_cerceve / sure << " çerçeve/sn\n";
    std::cout << "Gecikme ortalama:         "
              << (met.gecikme_ms.empty() ? 0.0
                                         : std::accumulate(met.gecikme_ms.begin(), met.gecikme_ms.end(), 0.0) /
                                               met.gecikme_ms.size())
              << " ms\n";
    std::cout << "Gecikme %95:              " << yuzdelik(met.gecikme_ms, 0.95) << " ms\n";
    std::cout << "Gecikme en yüksek:        " << yuzdelik(met.gecikme_ms, 1.0) << " ms\n";
    std::cout << "Kuyruk tepe doluluğu:     " << kuyruk.tepeDoluluk() << " / " << ayar.kuyruk_kapasitesi << "\n";
    std::cout << "Çıktılar: " << ayar.cikti << "/sunucu_izler.csv, birlesik.csv\n";
    return 0;
}
