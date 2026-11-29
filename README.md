# ZeroZest
Local build (simulator): `cmake -S . -B build -DZZ_SIM=ON && cmake --build build && ./build/zerozest`
Device .deb (arm64 host): `cmake -S . -B build && cmake --build build && (cd build && cpack -G DEB)`
Backend API: src/zz_backend.h (lib.c / player.c / bt.c are swappable reference implementations).
