# Builds the LVGL fonts in firmware/app/fonts/ from Inter (OFL) and Lucide icons (ISC).
# Usage, from the repo root in PowerShell:
#   tools/fonts/make_fonts.ps1 -Work <empty folder outside the repo>
# Needs Node (npx) and Python with fonttools. Downloads Inter 4.1 and installs
# lv_font_conv and lucide-static into -Work; nothing is installed globally.
param([Parameter(Mandatory = $true)][string]$Work)
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$out = Join-Path $root 'firmware/app/fonts'
New-Item -ItemType Directory -Force $Work, $out | Out-Null
$Work = (Resolve-Path $Work).Path
$fa = Join-Path $root 'firmware/.pio/libdeps/home/lvgl/scripts/built_in_font/FontAwesome5-Solid+Brands+Regular.woff'
if (-not (Test-Path $fa)) { throw "Build env 'home' once first (pio run -e home): it downloads LVGL with the symbol font." }

$zip = Join-Path $Work 'inter.zip'
if (-not (Test-Path $zip)) {
  $ProgressPreference = 'SilentlyContinue'
  Invoke-WebRequest -Uri 'https://github.com/rsms/inter/releases/download/v4.1/Inter-4.1.zip' -OutFile $zip
}
$inter = Join-Path $Work 'inter'
if (-not (Test-Path $inter)) { Expand-Archive $zip -DestinationPath $inter }
Push-Location $Work
try {
  if (-not (Test-Path 'node_modules/lv_font_conv')) { npm init -y *> $null; npm install --silent lv_font_conv lucide-static }
} finally { Pop-Location }
$conv = Join-Path $Work 'node_modules/.bin/lv_font_conv.cmd'
$lucide = Join-Path $Work 'node_modules/lucide-static/font/lucide.ttf'

# Digits switched to Inter's tabular forms, so changing numbers do not jitter.
foreach ($w in 'Light', 'Regular', 'SemiBold', 'Bold') {
  python (Join-Path $PSScriptRoot 'tnum.py') (Join-Path $inter "extras/ttf/Inter-$w.ttf") (Join-Path $Work "Inter-$w-tnum.ttf") | Out-Null
}
$text = '0x20-0x7E,0xB0,0xB7,0xD7,0x2013,0x2019,0x2022,0x2026,0x2190-0x2193,0x2212'
# LVGL's own symbol set (LV_SYMBOL_*), the same list as its Montserrat fonts.
$sym = '61441,61448,61451,61452,61453,61457,61459,61461,61465,61468,61473,61478,61479,61480,61502,61507,61512,61515,61516,61517,61521,61522,61523,61524,61543,61544,61550,61552,61553,61556,61559,61560,61561,61563,61587,61589,61636,61637,61639,61641,61664,61671,61674,61683,61724,61732,61787,61931,62016,62017,62018,62019,62020,62087,62099,62212,62189,62810,63426,63650'
# Lucide icons used by the UI (names in ui.cpp, kIc*).
$icons = '0xE0F5,0xE3A2,0xE038,0xE140,0xE29A,0xE11D,0xE3BF,0xE37F,0xE0E8,0xE153,0xE1CD,0xE163,0xE195,0xE0DF,0xE166,0xE1A5,0xE1C2,0xE17E,0xE1AE,0xE1AF,0xE145,0xE0BB,0xE0BA,0xE1AB,0xE1AC,0xE059,0xE06F,0xE06E,0xE042,0xE04A,0xE1F5,0xE106,0xE06C,0xE1B2,0xE193,0xE10B,0xE087,0xE11E,0xE178,0xE141,0xE1AD,0xE082,0xE0AE,0xE051,0xE1DF,0xE4A3,0xE0F9,0xE1BF,0xE186,0xE1B4,0xE45D'

function Make($name, $size, $weight, $range, [switch]$Symbols) {
  $a = @('--no-compress', '--no-prefilter', '--bpp', '4', '--size', $size, '--font', (Join-Path $Work "Inter-$weight-tnum.ttf"), '-r', $range)
  if ($Symbols) { $a += @('--font', $fa, '-r', $sym) }
  $a += @('--format', 'lvgl', '--lv-include', 'lvgl.h', '--force-fast-kern-format', '-o', (Join-Path $out "$name.c"))
  & $conv @a
  if ($LASTEXITCODE) { throw "lv_font_conv failed for $name" }
}
Make 'inter_12' 12 'Regular' $text -Symbols
Make 'inter_14' 14 'Regular' $text -Symbols
Make 'inter_14sb' 14 'SemiBold' $text -Symbols
Make 'inter_18b' 18 'Bold' $text -Symbols
Make 'inter_22b' 22 'Bold' $text -Symbols
Make 'inter_26b' 26 'Bold' $text -Symbols
Make 'inter_34b' 34 'Bold' $text -Symbols
Make 'inter_168sb' 168 'SemiBold' '0x30-0x3A'  # saver clock: heavy enough to read across a room
# lucide.ttf has layout tables lv_font_conv cannot read: copy it without them.
$lucideSub = Join-Path $Work 'lucide-sub.ttf'
python (Join-Path $PSScriptRoot 'strip_layout.py') $lucide $lucideSub
if ($LASTEXITCODE) { throw 'strip_layout.py failed' }
$lucide = $lucideSub
foreach ($s in 16, 22) {
  & $conv --no-compress --no-prefilter --bpp 4 --size $s --font $lucide -r $icons --format lvgl --lv-include lvgl.h -o (Join-Path $out "lucide_$s.c")
  if ($LASTEXITCODE) { throw "lv_font_conv failed for lucide_$s" }
}
Get-ChildItem $out -Filter *.c | ForEach-Object { '{0,-16} {1,8:N0} bytes of source' -f $_.Name, $_.Length }
