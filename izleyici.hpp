// izleyici.hpp
// Çoklu hedef izleyici: her hedef için bir Kalman filtresi ("iz") tutar.
//
// Her adımda yapılanlar:
//   1) Tüm izlerin konumu modelle bir adım ileri tahmin edilir.
//   2) Ölçümler izlere atanır (veri ilişkilendirme):
//        - kapı (gate): tahminden çok uzak ölçümler baştan elenir
//        - kalanlar arasında en yakın çiftler tek tek eşleştirilir
//   3) Eşleşen izler ölçümle düzeltilir, eşleşmeyenler "kaçırdı" sayılır.
//   4) Hiçbir ize atanmayan ölçümlerden yeni "geçici" izler başlatılır.
//   5) Uzun süre ölçüm alamayan izler silinir.
//
// Sahte alarmlara karşı iz yaşam döngüsü:
//   GECICI -> yeterince isabet alırsa ONAYLI olur; erken kaçırırsa silinir.
//   Sadece ONAYLI izler "gerçek hedef" olarak raporlanır.
#pragma once

#include <algorithm>
#include <vector>

#include "matris.hpp"
#include "simulasyon.hpp"

enum class IzDurumu { GECICI, ONAYLI };

struct IzParametreleri {
    double dt = 1.0;               // adım süresi
    double olcum_sigma = 3.0;      // ölçüm gürültüsü (R matrisi için)
    double surec_gurultu = 0.02;   // q: modelin ivme belirsizliği (Q matrisi için)
    double baslangic_hiz_var = 4.0;  // yeni izde hız belirsizliği (hızı bilmiyoruz)
    double kapi_esigi = 9.21;      // ki-kare, 2 serbestlik derecesi, %99
    int onay_isabet = 4;           // bu kadar isabetten sonra iz onaylanır
    int gecici_silme_kacirma = 2;  // geçici iz üst üste bu kadar kaçırırsa silinir
    int onayli_silme_kacirma = 8;  // onaylı iz üst üste bu kadar kaçırırsa silinir
};

struct Iz {
    int id;
    IzDurumu durum = IzDurumu::GECICI;
    Mat x;  // durum: [konum_x, konum_y, hız_x, hız_y]^T  (4x1)
    Mat P;  // durum belirsizliği (4x4)
    int isabet = 1;           // toplam eşleşen ölçüm sayısı
    int ardisik_kacirma = 0;  // üst üste eşleşemeyen adım sayısı
    bool bu_adim_eslesti = false;
};

class CokluHedefIzleyici {
public:
    explicit CokluHedefIzleyici(const IzParametreleri& p = IzParametreleri()) : p_(p) {
        const double dt = p_.dt;

        // F: durum geçiş matrisi. "Yeni konum = eski konum + hız * dt".
        F_ = Mat::birim(4);
        F_(0, 2) = dt;
        F_(1, 3) = dt;

        // H: ölçüm matrisi. Radar sadece konumu ölçer, hızı ölçmez.
        H_ = Mat(2, 4);
        H_(0, 0) = 1.0;
        H_(1, 1) = 1.0;

        // R: ölçüm gürültüsü kovaryansı.
        R_ = Mat(2, 2);
        R_(0, 0) = R_(1, 1) = p_.olcum_sigma * p_.olcum_sigma;

        // Q: süreç gürültüsü. Hedefin hızının adım adım rastgele hafifçe
        // değişebileceğini (sabit ivme gürültüsü modeli) varsayar.
        const double q = p_.surec_gurultu;
        Q_ = Mat(4, 4);
        Q_(0, 0) = Q_(1, 1) = q * dt * dt * dt * dt / 4.0;
        Q_(0, 2) = Q_(2, 0) = Q_(1, 3) = Q_(3, 1) = q * dt * dt * dt / 2.0;
        Q_(2, 2) = Q_(3, 3) = q * dt * dt;
    }

    // Bir adımlık ölçüm kümesini işler.
    void adim(const std::vector<Olcum>& olcumler) {
        // 1) Tahmin
        for (auto& iz : izler_) {
            tahmin(iz);
            iz.bu_adim_eslesti = false;
        }

        std::vector<bool> kullanildi(olcumler.size(), false);

        // 2) İlişkilendirme: önce onaylı izler, sonra geçiciler.
        // Onaylı izlere öncelik vermek, sahte alarmların güvenilir izleri
        // "çalmasını" engeller.
        iliskilendir(IzDurumu::ONAYLI, olcumler, kullanildi);
        iliskilendir(IzDurumu::GECICI, olcumler, kullanildi);

        // 3) Eşleşemeyen izler bu adımı kaçırdı
        for (auto& iz : izler_) {
            if (!iz.bu_adim_eslesti) iz.ardisik_kacirma++;
        }

        // 4) Hiçbir ize atanmayan ölçümlerden yeni geçici izler
        for (size_t j = 0; j < olcumler.size(); ++j) {
            if (!kullanildi[j]) yeniIz(olcumler[j]);
        }

        // 5) Ölü izleri sil
        izler_.erase(std::remove_if(izler_.begin(), izler_.end(),
                                    [this](const Iz& iz) {
                                        int limit = (iz.durum == IzDurumu::ONAYLI)
                                                        ? p_.onayli_silme_kacirma
                                                        : p_.gecici_silme_kacirma;
                                        return iz.ardisik_kacirma >= limit;
                                    }),
                     izler_.end());
    }

    // Şu an onaylı olan izler (gerçek hedef olarak raporlananlar).
    std::vector<Iz> onayliIzler() const {
        std::vector<Iz> sonuc;
        for (const auto& iz : izler_)
            if (iz.durum == IzDurumu::ONAYLI) sonuc.push_back(iz);
        return sonuc;
    }

    int olusturulanIzSayisi() const { return sonraki_id_ - 1; }

private:
    IzParametreleri p_;
    Mat F_, H_, R_, Q_;
    std::vector<Iz> izler_;
    int sonraki_id_ = 1;

    void tahmin(Iz& iz) const {
        iz.x = F_ * iz.x;
        iz.P = F_ * iz.P * F_.devrik() + Q_;
    }

    // Ölçümün izin tahminine "istatistiksel uzaklığı" (Mahalanobis uzaklığının karesi).
    // Sıradan uzaklıktan farkı: izin belirsizliğini hesaba katar. Belirsiz bir iz
    // için uzak bir ölçüm makuldür, çok emin bir iz için değildir.
    double kareUzaklik(const Iz& iz, const Olcum& o) const {
        Mat z(2, 1);
        z(0, 0) = o.x;
        z(1, 0) = o.y;
        Mat y = z - H_ * iz.x;                         // yenilik
        Mat S = H_ * iz.P * H_.devrik() + R_;          // yenilik kovaryansı
        Mat d2 = y.devrik() * ters2x2(S) * y;          // 1x1
        return d2(0, 0);
    }

    void guncelle(Iz& iz, const Olcum& o) const {
        Mat z(2, 1);
        z(0, 0) = o.x;
        z(1, 0) = o.y;
        Mat y = z - H_ * iz.x;                         // yenilik: ölçüm - tahmin
        Mat S = H_ * iz.P * H_.devrik() + R_;
        Mat K = iz.P * H_.devrik() * ters2x2(S);       // Kalman kazancı (4x2)
        iz.x = iz.x + K * y;
        iz.P = (Mat::birim(4) - K * H_) * iz.P;
    }

    struct Aday {
        double d2;
        size_t iz_idx;
        size_t olcum_idx;
    };

    // Verilen durumdaki izleri, henüz kullanılmamış ölçümlerle eşleştirir.
    // Yöntem: kapıdan geçen tüm (iz, ölçüm) çiftlerini uzaklığa göre sırala,
    // en yakın çiftten başlayarak her iz ve her ölçümü en fazla bir kez kullan.
    // (Açgözlü en-yakın-komşu. Optimal değil, ama basit ve çoğu durumda yeterli.)
    void iliskilendir(IzDurumu durum, const std::vector<Olcum>& olcumler,
                      std::vector<bool>& kullanildi) {
        std::vector<Aday> adaylar;
        for (size_t i = 0; i < izler_.size(); ++i) {
            if (izler_[i].durum != durum) continue;
            for (size_t j = 0; j < olcumler.size(); ++j) {
                if (kullanildi[j]) continue;
                double d2 = kareUzaklik(izler_[i], olcumler[j]);
                if (d2 < p_.kapi_esigi) adaylar.push_back({d2, i, j});
            }
        }
        std::sort(adaylar.begin(), adaylar.end(),
                  [](const Aday& a, const Aday& b) { return a.d2 < b.d2; });

        for (const auto& a : adaylar) {
            Iz& iz = izler_[a.iz_idx];
            if (iz.bu_adim_eslesti || kullanildi[a.olcum_idx]) continue;

            guncelle(iz, olcumler[a.olcum_idx]);
            iz.bu_adim_eslesti = true;
            iz.ardisik_kacirma = 0;
            iz.isabet++;
            kullanildi[a.olcum_idx] = true;

            if (iz.durum == IzDurumu::GECICI && iz.isabet >= p_.onay_isabet)
                iz.durum = IzDurumu::ONAYLI;
        }
    }

    // Tek bir ölçümden yeni iz başlatır. Hızı bilmiyoruz: 0 varsayıp
    // hız belirsizliğini yüksek tutuyoruz.
    void yeniIz(const Olcum& o) {
        Iz iz;
        iz.id = sonraki_id_++;
        iz.x = Mat(4, 1);
        iz.x(0, 0) = o.x;
        iz.x(1, 0) = o.y;
        iz.P = Mat(4, 4);
        iz.P(0, 0) = iz.P(1, 1) = p_.olcum_sigma * p_.olcum_sigma;
        iz.P(2, 2) = iz.P(3, 3) = p_.baslangic_hiz_var;
        iz.bu_adim_eslesti = true;  // bu adımda zaten ölçümle doğdu
        izler_.push_back(iz);
    }
};
