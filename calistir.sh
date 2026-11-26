#!/bin/sh
# Docker kullanmadan (Linux / WSL / macOS) tek komutla deneme:
#   sunucuyu ve 3 sensörü başlatır, bitince sonuçları değerlendirir.
set -e
make
rm -rf cikti
./sunucu --port 5000 --sensor-sayisi 3 --cikti ./cikti &
SUNUCU=$!
sleep 0.5
./sensor --id 1 --seed 101 --aralik-ms 10 --gercek cikti/gercek.csv &
./sensor --id 2 --seed 102 --aralik-ms 10 &
./sensor --id 3 --seed 103 --aralik-ms 10 &
wait $SUNUCU
python3 degerlendir.py
