# GGX LTC data

Eric Heitz, Jonathan Dupuy, Stephen Hill and David Neubelt,
[Real-Time Polygonal-Light Shading with Linearly Transformed Cosines](https://eheitzresearch.wordpress.com/415-2/),
ACM Transactions on Graphics 35(4), SIGGRAPH 2016.

The 64×64 data and rational edge approximation come from
[selfshadow/ltc_code](https://github.com/selfshadow/ltc_code/tree/31e5e96b54f98f33098f8503003119ba2231a1c6).
Retain [LICENSE](LICENSE) with source and include its contents in binary distributions.
CMake copies it to the runtime directory as LTC-LICENSE.txt.

To regenerate from a local checkout of commit `31e5e96b54f98f33098f8503003119ba2231a1c6`,
run from the SoftRender root with Python 3.10 or later.

```powershell
python tools/import_ltc_lut.py path/to/ltc_code/fit/results/ltc.js
```

Input SHA-256 after LF normalization is `21071160163defd419b8f754ab604a8e60c44fcf539bfff9916e0e8e82316c1d`.
Each row of LtcGgxData.inl packs g_ltc_1.xyzw and g_ltc_2.xy.
Roughness varies fastest, then sqrt(1 − N·V). The runtime uses explicit
horizon clipping and does not need the spherical-cap approximation.
