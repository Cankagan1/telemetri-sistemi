"""
degerlendir.py
Sunucunun ürettiği izleri gerçek hedef konumlarıyla karşılaştırır.

Girdi (cikti/ klasörü):
  gercek.csv         sensör 1'in yazdığı gerçek hedef konumları
  sunucu_izler.csv   her sensörün kendi izleyicisinin onaylı izleri
  birlesik.csv       sensörler birleştirildikten sonraki izler

Çıktı: ekrana ölçütler, cikti/birlesik.png ve cikti/rmse.png

Kullanım:
    python degerlendir.py            # ./cikti klasörünü kullanır
    python degerlendir.py baska_klasor
"""

import csv
import math
import sys
from collections import defaultdict
from pathlib import Path

import matplotlib.pyplot as plt

KLASOR = Path(sys.argv[1] if len(sys.argv) > 1 else "cikti")
ESLEME_MESAFESI = 15.0  # bir nokta gerçek hedefe bu kadar yakınsa "doğru" sayılır


def oku(ad):
    with open(KLASOR / ad, newline="", encoding="utf-8") as f:
        return list(csv.DictReader(f))


gercek = defaultdict(list)  # adım -> [(hedef_id, x, y)]
for r in oku("gercek.csv"):
    gercek[int(r["adim"])].append((int(r["hedef_id"]), float(r["x"]), float(r["y"])))

hedef_adim = sum(len(v) for v in gercek.values())


def en_yakin_hedef(adim, x, y):
    en_iyi, en_d = None, 1e18
    for hid, gx, gy in gercek.get(adim, []):
        d = math.hypot(x - gx, y - gy)
        if d < en_d:
            en_iyi, en_d = hid, d
    return en_iyi, en_d


def degerlendir(noktalar):
    """noktalar: [(adim, x, y)] -> (rmse, kapsama %, yanlış nokta sayısı)"""
    hata_kare, dogru, yanlis = 0.0, 0, 0
    kapsanan = set()
    for adim, x, y in noktalar:
        hid, d = en_yakin_hedef(adim, x, y)
        if hid is not None and d <= ESLEME_MESAFESI:
            hata_kare += d * d
            dogru += 1
            kapsanan.add((adim, hid))
        else:
            yanlis += 1
    rmse = math.sqrt(hata_kare / dogru) if dogru else float("nan")
    return rmse, 100.0 * len(kapsanan) / hedef_adim, yanlis


# Sensör bazında izler
sensor_noktalari = defaultdict(list)
for r in oku("sunucu_izler.csv"):
    sensor_noktalari[int(r["sensor_id"])].append((int(r["adim"]), float(r["x"]), float(r["y"])))

# Birleşik izler
birlesik = [(int(r["adim"]), float(r["x"]), float(r["y"]), int(r["sensor_sayisi"])) for r in oku("birlesik.csv")]

print(f"{'Kaynak':<28}{'RMSE':>8}{'Kapsama %':>12}{'Yanlış nokta':>14}")
rmseler = {}
for sid in sorted(sensor_noktalari):
    rmse, kap, yan = degerlendir(sensor_noktalari[sid])
    rmseler[f"Sensör {sid}"] = rmse
    print(f"{'Sensör ' + str(sid) + ' (tek başına)':<28}{rmse:>8.2f}{kap:>12.1f}{yan:>14}")

rmse_b, kap_b, yan_b = degerlendir([(a, x, y) for a, x, y, _ in birlesik])
rmseler["Birleşik"] = rmse_b
print(f"{'Birleşik (tüm sensörler)':<28}{rmse_b:>8.2f}{kap_b:>12.1f}{yan_b:>14}")

# Birden fazla sensörün doğruladığı noktalar
dogrulanmis = [(a, x, y) for a, x, y, n in birlesik if n >= 2]
rmse_d, kap_d, yan_d = degerlendir(dogrulanmis)
print(f"{'Birleşik (>=2 sensör onaylı)':<28}{rmse_d:>8.2f}{kap_d:>12.1f}{yan_d:>14}")

# --- Grafik 1: birleşik izler ---
plt.figure(figsize=(8, 8))
yollar = defaultdict(lambda: ([], []))
for adim, lst in gercek.items():
    for hid, x, y in lst:
        yollar[hid][0].append(x)
        yollar[hid][1].append(y)
for i, (hid, (xs, ys)) in enumerate(sorted(yollar.items())):
    plt.plot(xs, ys, "k--", linewidth=1, label="Gerçek yol" if i == 0 else None)

dogru_x, dogru_y, yanlis_x, yanlis_y, tek_x, tek_y = [], [], [], [], [], []
for adim, x, y, n in birlesik:
    if n < 2:  # sadece tek sensör görmüş: doğrulanmamış
        tek_x.append(x)
        tek_y.append(y)
        continue
    hid, d = en_yakin_hedef(adim, x, y)
    if hid is not None and d <= ESLEME_MESAFESI:
        dogru_x.append(x)
        dogru_y.append(y)
    else:
        yanlis_x.append(x)
        yanlis_y.append(y)
plt.scatter(tek_x, tek_y, s=6, c="lightgray", label="Tek sensörün izi (doğrulanmamış)")
plt.scatter(dogru_x, dogru_y, s=6, c="tab:blue", label=">=2 sensör onaylı, hedefe karşılık gelen")
plt.scatter(yanlis_x, yanlis_y, s=25, c="red", marker="x", label=">=2 sensör onaylı, hedefsiz")
plt.legend(loc="upper right")
plt.axis("equal")
plt.title("Sensör birleştirme sonrası izler")
plt.savefig(KLASOR / "birlesik.png", dpi=150)

# --- Grafik 2: RMSE karşılaştırması ---
plt.figure(figsize=(6, 4))
plt.bar(list(rmseler.keys()), list(rmseler.values()),
        color=["tab:gray"] * (len(rmseler) - 1) + ["tab:blue"])
plt.ylabel("Konum RMSE")
plt.title("Tek sensör ve birleştirme")
plt.tight_layout()
plt.savefig(KLASOR / "rmse.png", dpi=150)

plt.show()
