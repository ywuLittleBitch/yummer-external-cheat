# build_offsets.ps1 - gera offsets.json completo a partir de:
#   1) defaults compilados em roblox/offsets.hpp
#   2) dump do Karalhadadumper (namespace.Member -> valor)
#
# O loader (roblox/offsets.cpp) ZERA todo offset nao-estrutural antes de aplicar o JSON.
# Um JSON parcial, portanto, apaga o resto da tabela - foi o que deixou Camera.Position
# e Camera.Rotation em 0. Aqui toda chave da tabela sai no arquivo.
#
# Uso:
#   powershell -ExecutionPolicy Bypass -File tools\build_offsets.ps1 `
#       -Dump C:\Users\marcn\Downloads\robloxoffsets-version-70bb79661b974de9.txt

param(
    [Parameter(Mandatory = $true)][string]$Dump,
    [string]$Root = '',
    [string]$Out = ''
)

$ErrorActionPreference = 'Stop'

# Resolve a raiz do repo a partir do proprio script (tools\build_offsets.ps1 -> repo).
if (-not $Root) { $Root = Split-Path -Parent (Split-Path -Parent $PSCommandPath) }
if (-not (Test-Path (Join-Path $Root 'roblox\offsets.hpp'))) {
    $Root = (Get-Location).Path
}

$hpp = Join-Path $Root 'roblox\offsets.hpp'
$cpp = Join-Path $Root 'roblox\offsets.cpp'
if (-not (Test-Path $Dump)) { throw "dump nao encontrado: $Dump" }
if (-not (Test-Path $hpp))  { throw "offsets.hpp nao encontrado: $hpp" }
if (-not (Test-Path $cpp))  { throw "offsets.cpp nao encontrado: $cpp" }

# ---- 1) defaults compilados -------------------------------------------------
$defaults = @{}
foreach ($m in [regex]::Matches((Get-Content $hpp -Raw), 'uintptr_t\s+(\w+)\s*=\s*(\d+)\s*;')) {
    $defaults[$m.Groups[1].Value] = [uint64]$m.Groups[2].Value
}

# ---- 2) tabela chave -> campo ----------------------------------------------
$table = [ordered]@{}
foreach ($m in [regex]::Matches((Get-Content $cpp -Raw), '\{\s*"([^"]+)"\s*,\s*&Offsets::(\w+)\s*\}')) {
    $key = $m.Groups[1].Value
    if (-not $table.Contains($key)) { $table[$key] = $m.Groups[2].Value }
}

# ---- 3) dump namespace.Member -> valor -------------------------------------
$dumpMap = @{}
$ns = $null
foreach ($line in Get-Content $Dump) {
    if ($line -match '^\s*namespace\s+(\w+)') { $ns = $Matches[1]; continue }
    if ($ns -and $line -match '^\s*}\s*$') { $ns = $null; continue }
    if ($ns -and $line -match 'inline\s+constexpr\s+uintptr_t\s+(\w+)\s*=\s*(0x[0-9a-fA-F]+|\d+)\s*;') {
        $dumpMap["$ns.$($Matches[1])"] = [uint64]$Matches[2]
    }
}

# O dump repete Camera.Focus e Camera.focus (mesmo campo, grafias diferentes).
# Mantemos a primeira ocorrencia e ignoramos a duplicata - parser JSON estrito morre nisso.
$dupes = @{}
foreach ($m in [regex]::Matches((Get-Content $Dump -Raw), 'namespace\s+Camera\s*\{[^}]*\}')) {
    foreach ($f in [regex]::Matches($m.Value, '(\w+)\s*=\s*(0x[0-9a-fA-F]+)')) {
        $n = $f.Groups[1].Value.ToLowerInvariant()
        if ($dupes.ContainsKey($n)) { Write-Host "aviso: Camera.$($f.Groups[1].Value) duplicado no dump (case-insensitive)" }
        $dupes[$n] = $true
    }
}

# Mapeamentos explicitos onde o nome no hub difere do dump.
$alias = @{
    'Humanoid.Walkspeed'      = 'Humanoid.WalkSpeed'
    'Humanoid.Health'         = 'Humanoid.Health_XML'
    'Player.MaxZoomDistance'  = 'Player.CameraMaxZoomDistance'
    'Player.MinZoomDistance'  = 'Player.CameraMinZoomDistance'
    'Model.Scale'             = 'Model.ScaleFactor'
    'Model.PrimaryPart'       = 'Model.ModelMeshCFrame'
    'Camera.CFrame'           = 'Camera.Rotation'
    'World.worldStepsPerSec'  = 'WorldRoot.SimulationRate'
    'Workspace.ReadOnlyGravity' = 'Workspace.Gravity'
}

# Chaves que NAO vem do dump de membros: RVAs/ponteiros estaticos que so o dumper
# (pattern scan) resolve na build aberta. Ficam com o default compilado.
$keep_builtin = @(
    'VisualEngine.Pointer', 'FakeDataModel.Pointer', 'TaskScheduler.Pointer',
    'VisualEngine.Dimensions', 'VisualEngine.FakeDataModel', 'VisualEngine.RenderView',
    'VisualEngine.ViewMatrix', 'FakeDataModel.RealDataModel',
    'MouseService.MousePosition'
)

$out_obj = [ordered]@{}
$from_dump = 0
$from_builtin = 0
$missing = 0

foreach ($key in $table.Keys) {
    $field = $table[$key]
    $value = $null

    if ($keep_builtin -contains $key) {
        $value = $defaults[$field]
        $from_builtin++
    }
    else {
        $lookup = if ($alias.ContainsKey($key)) { $alias[$key] } else { $key }
        if ($dumpMap.ContainsKey($lookup) -and $dumpMap[$lookup] -ne 0) {
            $value = $dumpMap[$lookup]
            $from_dump++
        }
        elseif ($defaults.ContainsKey($field) -and $defaults[$field] -ne 0) {
            $value = $defaults[$field]
            $from_builtin++
        }
        else {
            $value = 0
            $missing++
        }
    }

    $out_obj[$key] = '0x{0:x}' -f $value
}

# Chaves do dump que a tabela nao tem ainda: reportadas para nao sumirem em silencio.
$known = @{}
foreach ($key in $table.Keys) { $known[$(if ($alias.ContainsKey($key)) { $alias[$key] } else { $key })] = $true }
$unmapped = @($dumpMap.Keys | Where-Object { -not $known.ContainsKey($_) } | Sort-Object)

$json = [ordered]@{
    game       = 'roblox'
    version    = (Select-String -Path $Dump -Pattern 'Roblox Version\s*:\s*(\S+)' | ForEach-Object { $_.Matches[0].Groups[1].Value } | Select-Object -First 1)
    updated_at = (Get-Date -Format 'HH:mm dd/MM/yyyy')
    source     = Split-Path -Leaf $Dump
    offsets    = $out_obj
}
$text = $json | ConvertTo-Json -Depth 4

$targets = if (-not [string]::IsNullOrEmpty($Out)) { @($Out) } else { @((Join-Path $Root 'offsets.json')) }
foreach ($t in $targets) {
    $dir = Split-Path -Parent $t
    if ($dir -and -not (Test-Path $dir)) { New-Item -ItemType Directory -Path $dir -Force | Out-Null }
    Set-Content -Path $t -Value $text -Encoding UTF8
    Write-Host "escrito: $t"
}

Write-Host ("chaves={0}  do_dump={1}  do_builtin={2}  sem_valor={3}  nao_mapeadas_no_dump={4}" -f `
    $table.Count, $from_dump, $from_builtin, $missing, $unmapped.Count)
if ($unmapped.Count -gt 0) {
    Write-Host ("nao mapeadas (primeiras 40): " + (($unmapped | Select-Object -First 40) -join ', '))
}
