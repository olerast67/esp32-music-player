# TJpgDec R0.03 (ChaN)

JPEG decoder for the album art (`../../src/cover_decode.c`). Licence: ChaN's TJpgDec
licence (free use, modification and redistribution; redistributions of source code must
retain the copyright notice), text in `LICENSE.txt` and at the top of `tjpgd.c` and
`tjpgd.h`. Project page: http://elm-chan.org/fsw/tjpgd/

## Origin

The files come from the copy of TJpgDec R0.03 that LVGL 9.6 bundles in
`src/libs/tjpgd` (managed component `lvgl__lvgl`). LVGL changed that copy for its own
image decoder; these changes were reverted to the upstream R0.03 behaviour:

- `tjpgd.h` includes `<stdint.h>`, `<stddef.h>` and `<string.h>` instead of LVGL's headers,
  and the `LV_USE_TJPGD` guards are gone.
- `restart()`, `mcu_load()` and `mcu_output()` are static again (LVGL exported them as
  `jd_restart`, `jd_mcu_load`, `jd_mcu_output`); `JDEC` lost LVGL's fields `rst`, `rsc` and
  `pool_original`.
- RGB888 output is in R, G, B order again (LVGL writes B, G, R).
- The grayscale output (`JD_FORMAT 2`), the descaling of 1/2 and 1/4 and the DC-only 1/8
  path of `mcu_output()` are restored; LVGL removed them because it builds with
  `JD_USE_SCALE 0`.

Changes of this project:

- `jd_prepare` and `jd_decomp` link as `emp_jd_prepare` and `emp_jd_decomp` (macros in
  `tjpgd.h`): the ESP32 ROM linker script and LVGL's copy provide the original names.
- `tjpgdcnf.h`: `JD_USE_SCALE 1`, `JD_FASTDECODE 2`, `JD_TBLCLIP 1`, `JD_SZBUF 1024`.
- Corrupt data cannot overflow signed integers any more (undefined behaviour, found by the
  host fuzz test under UBSan): `dequant()` de-quantizes in 64 bits and clamps the
  coefficients to +-2^19 (valid 8-bit data stays below 2^17), and the IDCT multiplies with
  `MULS()`, which wraps in unsigned arithmetic. Valid pictures decode exactly as before.

The host tests in `../../test_host` decode JPEG files of every supported layout (4:4:4,
4:2:2, 4:2:0, grayscale, restart markers, odd sizes) at all four scales and compare the
result with the source pattern. Before replacing these files with a newer TJpgDec, compare
them with the archive from elm-chan.org and keep the list above up to date.
