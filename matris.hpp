// matris.hpp
// Kalman filtresi için gereken küçük bir matris sınıfı.
// Harici kütüphane (Eigen vb.) kullanmamak için sıfırdan yazıldı.
// Matrisler küçük (en fazla 4x4) olduğu için performans sorun değil.
#pragma once

#include <stdexcept>
#include <vector>

struct Mat {
    int satir;
    int sutun;
    std::vector<double> v;  // satır satır düz dizi

    Mat(int s = 0, int c = 0, double deger = 0.0)
        : satir(s), sutun(c), v(static_cast<size_t>(s) * c, deger) {}

    double& operator()(int i, int j) { return v[static_cast<size_t>(i) * sutun + j]; }
    double operator()(int i, int j) const { return v[static_cast<size_t>(i) * sutun + j]; }

    static Mat birim(int n) {
        Mat m(n, n);
        for (int i = 0; i < n; ++i) m(i, i) = 1.0;
        return m;
    }

    Mat devrik() const {
        Mat t(sutun, satir);
        for (int i = 0; i < satir; ++i)
            for (int j = 0; j < sutun; ++j) t(j, i) = (*this)(i, j);
        return t;
    }
};

inline Mat operator*(const Mat& a, const Mat& b) {
    if (a.sutun != b.satir) throw std::runtime_error("Matris boyutları çarpıma uygun değil");
    Mat s(a.satir, b.sutun);
    for (int i = 0; i < a.satir; ++i)
        for (int k = 0; k < a.sutun; ++k)
            for (int j = 0; j < b.sutun; ++j) s(i, j) += a(i, k) * b(k, j);
    return s;
}

inline Mat operator+(const Mat& a, const Mat& b) {
    if (a.satir != b.satir || a.sutun != b.sutun) throw std::runtime_error("Toplama için boyutlar farklı");
    Mat s(a.satir, a.sutun);
    for (size_t i = 0; i < a.v.size(); ++i) s.v[i] = a.v[i] + b.v[i];
    return s;
}

inline Mat operator-(const Mat& a, const Mat& b) {
    if (a.satir != b.satir || a.sutun != b.sutun) throw std::runtime_error("Çıkarma için boyutlar farklı");
    Mat s(a.satir, a.sutun);
    for (size_t i = 0; i < a.v.size(); ++i) s.v[i] = a.v[i] - b.v[i];
    return s;
}

inline Mat operator*(double k, const Mat& a) {
    Mat s(a.satir, a.sutun);
    for (size_t i = 0; i < a.v.size(); ++i) s.v[i] = k * a.v[i];
    return s;
}

// 2x2 matrisin tersi. Kalman'da yenilik kovaryansı S her zaman 2x2 olduğu için
// genel bir ters alma algoritması yerine bu yeterli.
inline Mat ters2x2(const Mat& a) {
    if (a.satir != 2 || a.sutun != 2) throw std::runtime_error("ters2x2 sadece 2x2 matris için");
    double det = a(0, 0) * a(1, 1) - a(0, 1) * a(1, 0);
    if (det == 0.0) throw std::runtime_error("Matris tersi alınamıyor (determinant 0)");
    Mat t(2, 2);
    t(0, 0) = a(1, 1) / det;
    t(0, 1) = -a(0, 1) / det;
    t(1, 0) = -a(1, 0) / det;
    t(1, 1) = a(0, 0) / det;
    return t;
}
