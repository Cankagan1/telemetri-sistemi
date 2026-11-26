# Çok Sensörlü Telemetri ve Hedef Takip Sistemi (C++, Docker)

Birden fazla sanal radarın TCP üzerinden gönderdiği ölçümleri eş zamanlı alan, her sensör için çoklu hedef takibi yapan ve sensörlerin sonuçlarını birleştiren bir sunucu. Sunucu ve sensörler ayrı Docker konteynerlerinde çalışıyor, tek komutla ayağa kalkıyor.

Bu proje, [çoklu hedef takip çalışmamın](https://github.com/Cankagan1/coklu-hedef-takip) üstüne kurulu. Orada takip algoritmasını (Kalman filtresi, veri ilişkilendirme) tek bir programda yazmıştım. Burada aynı izleyiciyi (`izleyici.hpp`, değişmeden) ağ üzerinden beslenen bir sistemin parçası hâline getirdim.

## Mimari

```
sensör 1 --TCP--> [okuyucu thread 1] --+
sensör 2 --TCP--> [okuyucu thread 2] --+--> [sınırlı kuyruk] --> [işleyici thread]
sensör 3 --TCP--> [okuyucu thread 3] --+                         sensör başına izleyici
                                                                 + sensör birleştirme
```

- **Sensör (`sensor.cpp`):** Simülasyondan gürültülü ve sahte alarmlı ölçüm üretir, her adımı bir mesaj olarak sunucuya yollar. Üç sensör aynı hedefleri görür ama her birinin gürültüsü bağımsızdır.
- **Sunucu (`sunucu.cpp`):** Ana thread bağlantıları kabul eder, her bağlantı için bir okuyucu thread açar. Okuyucular mesajları çözüp ortak bir kuyruğa koyar. Tek bir işleyici thread kuyruktan alıp her sensör için ayrı çoklu hedef izleyiciyi çalıştırır.
- **Sensör birleştirme:** Aynı adımın verisi tüm sensörlerden gelince, farklı sensörlerin birbirine yakın izleri aynı hedef sayılır ve ortalaması alınır.

### Tasarım kararları

- **Mesaj formatı:** Satır tabanlı düz metin (`FRAME <sensör> <adım> <n> x1 y1 ...`). TCP bir mesaj değil bayt akışı verdiği için sunucu gelen veriyi tamponlayıp `\n` ile mesajlara böler. Bir mesaj iki paketle de gelse, tek pakette iki mesaj da gelse doğru çalışır.
- **Üretici-tüketici ve geri basınç:** Okuyucular ile işleyici arasındaki kuyruk sınırlı kapasiteli (`mutex` + `condition_variable`). Kuyruk dolarsa okuyucu bekler. Böylece hızlı bir sensör yavaş sunucuyu bellek taşırarak çökertemez, veri de kaybolmaz.
- **İzleyiciler tek thread'de:** İzleyici nesnelerine sadece işleyici thread dokunduğu için kilit gerekmiyor. Paylaşımlı durum sadece kuyruk ve sayaçlarda.
- **Bozuk veriye dayanıklılık:** Çözülemeyen, eksik ölçümlü veya sınırsız uzun satırlar sayılıp atlanır, sunucu çökmez.
- **Sensör yeniden bağlanma:** Docker'da sunucu konteyneri geç ayağa kalkabileceği için sensörler bağlantıyı 10 saniyeye kadar yeniden dener.
- **Sensör ID'si:** Mesajlara hedefin kimliği konmuyor, çünkü gerçek bir radar bunu bilmez. İzleyici sadece x ve y görüyor.

## Sonuçlar

3 sensör, 200 adım, her sensör kendi gürültüsüyle (`seed` 101, 102, 103). Konum hatası gerçek hedef konumuna göre RMSE olarak ölçüldü (küçük = iyi).

| Kaynak | RMSE | Hedef kapsama | Hedefsiz nokta |
|---|---|---|---|
| Sensör 1 (tek başına) | 2.26 | %97.6 | 62 |
| Sensör 2 (tek başına) | 2.21 | %96.9 | 125 |
| Sensör 3 (tek başına) | 2.26 | %97.7 | 98 |
| Birleşik (tüm sensörler) | 1.61 | %97.9 | 241 |
| **Birleşik (en az 2 sensör onaylı)** | **1.29** | **%97.6** | **23** |

![Birleşik izler](goruntuler/birlesik.png)
![RMSE karşılaştırması](goruntuler/rmse.png)

### Sistem ölçümleri

| Test | Sonuç |
|---|---|
| Normal çalışma (sensörler 10 ms aralıkla) | 600 çerçeve, ortalama gecikme 0.14 ms, en yüksek 2.63 ms |
| Yük testi (sensörler beklemeden gönderiyor, kuyruk kapasitesi 8) | 600/600 çerçeve işlendi, kuyruk 8/8'e kadar doldu, veri kaybı yok, yaklaşık 10 000 çerçeve/sn |
| Bozuk veri testi | 3 geçersiz satır sayıldı, 3 geçerli çerçeve (yarım gelen satır, `\r\n` sonlu satır, 0 ölçümlü çerçeve dahil) doğru işlendi |

Gecikme, sunucunun çerçeveyi aldığı andan işlemenin bittiği ana kadar geçen süre. Sensörden sunucuya ağ gecikmesi dahil değil.

## Çıkarımlar

- **Birleştirme doğruluğu artırıyor.** Tek sensörün hatası yaklaşık 2.24, üç sensörün onayladığı noktalarda 1.29. Bağımsız gürültülü üç tahminin ortalamasında hata yaklaşık √3 kat azalır (2.24 / 1.73 ≈ 1.29), sonuç bununla uyumlu.
- **Çapraz doğrulama sahte izleri eliyor.** Sahte alarmlar rastgele olduğu için iki farklı sensörde aynı yerde sahte iz oluşması çok zor. Tüm birleşik noktalarda 241 hedefsiz nokta varken, en az 2 sensörün onayladıklarında 23'e düşüyor, kapsama ise neredeyse aynı kalıyor (%97.9 → %97.6). Grafikteki gri noktalar tek sensörün gördüğü doğrulanmamış izler.
- **Kalan 23 hedefsiz nokta (kırmızı çarpılar) çoğunlukla hedefler bittikten sonra izlerin tahminle devam ettiği adımlar.** İzleyici hedefi kaybettiğini 8 adım sonra anlıyor, bu bilinçli bir ayar: kaçırılan tespitler normal.
- **Geri basınç gerçekten devreye giriyor.** Kuyruğu 8 elemana düşürüp sensörleri sınırsız hızda çalıştırınca kuyruk tamamen doldu, okuyucu thread'ler yer açılana kadar bekledi ve hiçbir çerçeve kaybolmadı.

## Sınırlamalar

- Sunucu ve sensör POSIX soketleri kullanıyor (Linux, macOS, WSL). Windows'ta doğrudan derlenmez, Docker ile çalışır.
- Sensör birleştirme basit: izler aynı adımda ve yakınsa ortalama alınıyor. Gerçek sistemlerde sensör belirsizliklerine göre ağırlıklı birleştirme (iz-iz füzyonu) gerekir.
- Sensörlerin saatleri senkron kabul ediliyor, adım numarası ortak zaman ekseni sayılıyor.
- Tek işleyici thread kullanılıyor. Çok sayıda sensörde izleyiciler paralel çalıştırılabilir.
- Şifreleme, kimlik doğrulama ve bağlantı koptuğunda sensörün kaldığı yerden devam etmesi yok.
- Veri simüle, gerçek sensör verisi değil.

## Çalıştırma

### Docker ile (önerilen)

```
docker compose up --build
```

Sunucu ve 3 sensör ayağa kalkar, birkaç saniyede biter. Sonuçlar `cikti/` klasörüne yazılır. Sonra:

```
pip install matplotlib
python degerlendir.py
```

### Docker olmadan (Linux, macOS, WSL)

```
./calistir.sh
```

Veya elle:

```
make
./sunucu --port 5000 --sensor-sayisi 3 --cikti ./cikti
./sensor --id 1 --seed 101 --aralik-ms 10 --gercek cikti/gercek.csv   # ayrı terminalde
./sensor --id 2 --seed 102 --aralik-ms 10                              # ayrı terminalde
./sensor --id 3 --seed 103 --aralik-ms 10                              # ayrı terminalde
python3 degerlendir.py
```

`--aralik-ms 0` verirsen sensörler beklemeden gönderir (yük testi). `--kuyruk 8` ile sunucu kuyruğunu küçültüp geri basıncı görebilirsin.

## Dosyalar

| Dosya | Görevi |
|---|---|
| `sunucu.cpp` | TCP sunucu, thread'ler, kuyruk, sensör birleştirme, metrikler |
| `sensor.cpp` | Sanal radar istemcisi |
| `protokol.hpp` | Mesaj formatı, kodlama ve güvenli çözme |
| `izleyici.hpp` | Çoklu hedef izleyici (Kalman, ilişkilendirme, iz yönetimi) |
| `simulasyon.hpp` | Hedefler, ölçüm gürültüsü, sahte alarmlar |
| `matris.hpp` | Küçük matris sınıfı |
| `degerlendir.py` | Sunucu çıktısını gerçek konumlarla karşılaştırır, grafik çizer |
| `Dockerfile`, `docker-compose.yml` | Konteynerli çalıştırma |

## Kullanılan teknolojiler

C++17 (POSIX soketler, std::thread, mutex, condition_variable), Docker, Docker Compose, Python (Matplotlib)

## Sonraki adımlar

- Sensör belirsizliğine göre ağırlıklı iz-iz füzyonu
- İzleyicilerin paralel çalıştırılması ve çok sensörde ölçeklenme testi
- Gerçek zamanlı bir izleme arayüzü
