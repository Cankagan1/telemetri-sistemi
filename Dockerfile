FROM gcc:13
WORKDIR /app
COPY *.hpp *.cpp ./
RUN g++ -O2 -std=c++17 -pthread -o sunucu sunucu.cpp \
 && g++ -O2 -std=c++17 -pthread -o sensor sensor.cpp
