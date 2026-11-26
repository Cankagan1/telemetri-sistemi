// sensor.cpp
// Sanal radar: simülasyondan ölçüm üretir ve TCP ile sunucuya gönderir.
//
// Kullanım:
//   ./sensor --host 127.0.0.1 --port 5000 --id 1 --seed 101 --aralik-ms 20
//            [--gercek gercek.csv]
//
//   --aralik-ms 0   beklemeden mümkün olan en hızlı gönderir (yük testi)
//   --gercek dosya  gerçek hedef konumlarını CSV'ye yazar (değerlendirme için)
//
// Her sensör AYNI hedefleri görür ama kendi gürültüsüyle (farklı seed).

#include <arpa/inet.h>
#include <netdb.h>
#include <sys/socket.h>
#include <unistd.h>

#include <chrono>
#include <cstring>
#include <fstream>
#include <iostream>
#include <string>
#include <thread>

#include "protokol.hpp"
#include "simulasyon.hpp"

namespace {

struct Ayarlar {
    std::string host = "127.0.0.1";
    std::string port = "5000";
    int id = 1;
    unsigned seed = 101;
    int aralik_ms = 20;
    std::string gercek_dosya;
};

Ayarlar argumanlariOku(int argc, char** argv) {
    Ayarlar a;
    for (int i = 1; i + 1 < argc; i += 2) {
        std::string k = argv[i], v = argv[i + 1];
        if (k == "--host") a.host = v;
        else if (k == "--port") a.port = v;
        else if (k == "--id") a.id = std::stoi(v);
        else if (k == "--seed") a.seed = static_cast<unsigned>(std::stoul(v));
        else if (k == "--aralik-ms") a.aralik_ms = std::stoi(v);
        else if (k == "--gercek") a.gercek_dosya = v;
        else std::cerr << "Bilinmeyen argüman: " << k << "\n";
    }
    return a;
}

// Sunucuya bağlanır. Docker'da sunucu konteyneri biraz geç ayağa kalkabileceği
// için başarısız olursa belli aralıklarla tekrar dener.
int baglan(const std::string& host, const std::string& port) {
    for (int deneme = 0; deneme < 50; ++deneme) {
        addrinfo ipucu{};
        ipucu.ai_family = AF_UNSPEC;
        ipucu.ai_socktype = SOCK_STREAM;
        addrinfo* sonuc = nullptr;
        if (getaddrinfo(host.c_str(), port.c_str(), &ipucu, &sonuc) == 0) {
            for (addrinfo* p = sonuc; p != nullptr; p = p->ai_next) {
                int fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
                if (fd < 0) continue;
                if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) {
                    freeaddrinfo(sonuc);
                    return fd;
                }
                close(fd);
            }
            freeaddrinfo(sonuc);
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(200));
    }
    return -1;
}

// send() tek seferde her şeyi göndermeyebilir; hepsi gidene kadar döngü.
bool hepsiniGonder(int fd, const std::string& veri) {
    size_t gonderilen = 0;
    while (gonderilen < veri.size()) {
        ssize_t n = send(fd, veri.data() + gonderilen, veri.size() - gonderilen, MSG_NOSIGNAL);
        if (n <= 0) return false;
        gonderilen += static_cast<size_t>(n);
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    Ayarlar a = argumanlariOku(argc, argv);

    SimParametreleri sp;
    sp.seed = a.seed;
    Simulasyon sim(sp);

    if (!a.gercek_dosya.empty()) {
        std::ofstream f(a.gercek_dosya);
        f << "adim,hedef_id,x,y\n" << std::fixed << std::setprecision(3);
        for (int k = 0; k < sp.adim_sayisi; ++k)
            for (const auto& h : sim.hedefler())
                if (h.aktif(k)) f << k << "," << h.id << "," << h.x(k) << "," << h.y(k) << "\n";
    }

    int fd = baglan(a.host, a.port);
    if (fd < 0) {
        std::cerr << "[sensor " << a.id << "] sunucuya bağlanılamadı: " << a.host << ":" << a.port << "\n";
        return 1;
    }
    std::cout << "[sensor " << a.id << "] bağlandı, " << sp.adim_sayisi << " adım gönderilecek\n";

    auto baslangic = std::chrono::steady_clock::now();
    for (int k = 0; k < sp.adim_sayisi; ++k) {
        if (a.aralik_ms > 0)  // her adımı zamanında göndermek için mutlak zamana kadar bekle
            std::this_thread::sleep_until(baslangic + std::chrono::milliseconds(a.aralik_ms) * k);

        std::vector<Olcum> olcumler = sim.olcumUret(k);
        if (!hepsiniGonder(fd, cerceveKodla(a.id, k, olcumler))) {
            std::cerr << "[sensor " << a.id << "] gönderim başarısız (sunucu kapandı mı?)\n";
            close(fd);
            return 1;
        }
    }
    hepsiniGonder(fd, byeKodla(a.id));
    close(fd);
    std::cout << "[sensor " << a.id << "] bitti\n";
    return 0;
}
