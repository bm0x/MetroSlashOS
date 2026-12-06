$ErrorActionPreference = 'Stop'
$Root = Split-Path -Parent $PSScriptRoot
$Src  = Join-Path $Root "assets\fonts"
$Out  = Join-Path $Root "firmware\os\src\fonts"
New-Item -ItemType Directory -Force -Path $Out | Out-Null

$RangeFull = "0x20-0x7E,0xA1,0xB0,0xB7,0xBF,0xC1,0xC9,0xCD,0xD1,0xD3,0xDA,0xDC,0xE1,0xE9,0xED,0xF1,0xF3,0xFA,0xFC"

# --no-compress generates bitmap_format = 0 (LV_FONT_FMT_TXT_PLAIN): 100% compatible & 3x faster rendering!
& npx.cmd --yes lv_font_conv --no-compress --bpp 4 --size 48 --font "$Src\Doto-ExtraBold.ttf"        --range "0x20-0x7E,0xB0,0xB7" --format lvgl --lv-include lvgl.h -o "$Out\font_doto_48.c"
& npx.cmd --yes lv_font_conv --no-compress --bpp 4 --size 28 --font "$Src\Doto-Bold.ttf"             --range $RangeFull            --format lvgl --lv-include lvgl.h -o "$Out\font_doto_28.c"
& npx.cmd --yes lv_font_conv --no-compress --bpp 4 --size 20 --font "$Src\SpaceGrotesk-SemiBold.ttf" --range $RangeFull            --format lvgl --lv-include lvgl.h -o "$Out\font_sg_20.c"
& npx.cmd --yes lv_font_conv --no-compress --bpp 4 --size 16 --font "$Src\SpaceGrotesk-Regular.ttf"  --range $RangeFull            --format lvgl --lv-include lvgl.h -o "$Out\font_sg_16.c"
& npx.cmd --yes lv_font_conv --no-compress --bpp 4 --size 14 --font "$Src\SpaceMono-Regular.ttf"     --range $RangeFull            --format lvgl --lv-include lvgl.h -o "$Out\font_sm_14.c"
& npx.cmd --yes lv_font_conv --no-compress --bpp 4 --size 12 --font "$Src\SpaceMono-Bold.ttf"        --range $RangeFull            --format lvgl --lv-include lvgl.h -o "$Out\font_sm_12.c"

Write-Host "[OK] Fuentes NothingOS regeneradas sin compresión (bitmap_format=0) en $Out" -ForegroundColor Green
