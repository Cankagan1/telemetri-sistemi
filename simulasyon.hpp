// simulasyon.hpp
// Radar simülasyonu: birden fazla hedef, gürültülü ölçümler, kaçırılan
// tespitler ve sahte alarmlar (clutter).
#pragma once

#include <algorithm>
#include <random>
#include <vector>

// Radarın bir adımda gördüğü tek bir nokta.
// hedef_id sadece değerlendirme ve görselleştirme için tutulur:
// -1 = sahte alarm, >= 0 = o hedeften gelen gerçek tespit.
// İzleyici (tracker) bu alanı KULLANMAZ; gerçek bir radar da bunu bilemez.
struct Olcum {
    double x;
    double y;
    int hedef_id;
};

// Sabit hızla giden bir hedef.
struct Hedef {
    int id;
    int baslangic;  // ilk görünür olduğu adım
    int bitis;      // son görünür olduğu adım (dahil)
    double x0, y0;  // başlangıç konumu
    double vx, vy;  // hız (birim / adım)

    bool aktif(int adim) const { return adim >= baslangic && adim <= bitis; }
    double x(int adim) const { return x0 + vx * (adim - baslangic); }
    double y(int adim) const { return y0 + vy * (adim - baslangic); }
};

struct SimParametreleri {
    int adim_sayisi = 200;
    double alan = 300.0;            // gözetleme alanı: [0, alan] x [0, alan]
    double olcum_sigma = 3.0;       // ölçüm gürültüsü standart sapması
    double tespit_olasiligi = 0.9;  // hedefin bir adımda görülme olasılığı
    double sahte_alarm_ort = 10.0;  // adım başına ortalama sahte alarm sayısı
    unsigned seed = 42;
};

class Simulasyon {
public:
    explicit Simulasyon(const SimParametreleri& p = SimParametreleri())
        : p_(p), rng_(p.seed) {
        // Dört hedef. T1 ve T2 yaklaşık adım 84'te birbirinin yakınından geçer;
        // izleyicinin zor kısmı burası (ölçüm hangi hedefe ait?).
        hedefler_ = {
            {1, 0, 150, 20.0, 30.0, 1.6, 1.2},
            {2, 0, 150, 280.0, 15.0, -1.5, 1.4},
            {3, 20, 180, 150.0, 290.0, 0.2, -1.7},
            {4, 50, 199, 40.0, 250.0, 1.4, -0.9},
        };
    }

    const std::vector<Hedef>& hedefler() const { return hedefler_; }
    const SimParametreleri& parametreler() const { return p_; }

    // Verilen adımda radarın ürettiği tüm ölçümleri döndürür.
    std::vector<Olcum> olcumUret(int adim) {
        std::vector<Olcum> sonuc;
        std::normal_distribution<double> gurultu(0.0, p_.olcum_sigma);
        std::uniform_real_distribution<double> bir(0.0, 1.0);

        // Gerçek tespitler
        for (const auto& h : hedefler_) {
            if (!h.aktif(adim)) continue;
            if (bir(rng_) > p_.tespit_olasiligi) continue;  // bu adımda kaçırıldı
            sonuc.push_back({h.x(adim) + gurultu(rng_), h.y(adim) + gurultu(rng_), h.id});
        }

        // Sahte alarmlar: alanda rastgele noktalar
        std::poisson_distribution<int> sahte_sayi(p_.sahte_alarm_ort);
        std::uniform_real_distribution<double> konum(0.0, p_.alan);
        int k = sahte_sayi(rng_);
        for (int i = 0; i < k; ++i) sonuc.push_back({konum(rng_), konum(rng_), -1});

        // Sıralamadan bilgi sızmasın diye karıştır.
        std::shuffle(sonuc.begin(), sonuc.end(), rng_);
        return sonuc;
    }

private:
    SimParametreleri p_;
    std::mt19937 rng_;
    std::vector<Hedef> hedefler_;
};
