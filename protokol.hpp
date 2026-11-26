// protokol.hpp
// Sensör ile sunucu arasındaki mesaj formatı: satır tabanlı düz metin (TCP üzerinden).
//
//   FRAME <sensor_id> <adim> <n> <x1> <y1> <x2> <y2> ...   bir adımlık radar ölçümleri
//   BYE <sensor_id>                                          sensör bağlantıyı bitiriyor
//
// Her mesaj '\n' ile biter. TCP bir "akış" olduğu için mesaj sınırlarını bu
// satır sonu karakteri belirler; bir mesaj birden fazla paketle de gelebilir,
// aynı pakette birden fazla mesaj da gelebilir. Sunucu bunu tamponlayarak çözer.
//
// Not: hedef_id (hangi hedeften geldiği) protokolde YOK. Gerçek bir radar da
// bunu bilmez; izleyici sadece x ve y görür.
#pragma once

#include <iomanip>
#include <sstream>
#include <string>
#include <vector>

#include "simulasyon.hpp"

struct Cerceve {
    int sensor_id = 0;
    int adim = 0;
    std::vector<Olcum> olcumler;
};

inline std::string cerceveKodla(int sensor_id, int adim, const std::vector<Olcum>& olcumler) {
    std::ostringstream s;
    s << std::fixed << std::setprecision(3);
    s << "FRAME " << sensor_id << " " << adim << " " << olcumler.size();
    for (const auto& o : olcumler) s << " " << o.x << " " << o.y;
    s << "\n";
    return s.str();
}

inline std::string byeKodla(int sensor_id) { return "BYE " + std::to_string(sensor_id) + "\n"; }

enum class SatirTuru { CERCEVE, BYE, GECERSIZ };

struct CozulenSatir {
    SatirTuru tur = SatirTuru::GECERSIZ;
    Cerceve cerceve;  // tur == CERCEVE ise dolu
    int sensor_id = 0;  // tur == BYE ise dolu
};

// Tek bir satırı çözer. Bozuk/eksik satırda GECERSIZ döner (sunucu çökmez).
inline CozulenSatir satirCoz(const std::string& satir) {
    CozulenSatir sonuc;
    std::istringstream ss(satir);
    std::string komut;
    ss >> komut;

    if (komut == "FRAME") {
        int id = 0, adim = 0, n = 0;
        ss >> id >> adim >> n;
        if (ss.fail() || n < 0 || n > 10000) return sonuc;
        Cerceve c;
        c.sensor_id = id;
        c.adim = adim;
        for (int i = 0; i < n; ++i) {
            double x = 0, y = 0;
            ss >> x >> y;
            if (ss.fail()) return sonuc;  // söylenen sayıda ölçüm gelmedi
            c.olcumler.push_back({x, y, -1});
        }
        sonuc.tur = SatirTuru::CERCEVE;
        sonuc.cerceve = std::move(c);
    } else if (komut == "BYE") {
        int id = 0;
        ss >> id;
        if (ss.fail()) return sonuc;
        sonuc.tur = SatirTuru::BYE;
        sonuc.sensor_id = id;
    }
    return sonuc;
}
