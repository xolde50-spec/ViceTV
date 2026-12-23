# ViceTV 2.5, créé par xolde : copie le mod dans le dossier "mods" du jeu, et ViceHook s'il manque.
param([string]$Dossier, [string[]]$Chercher, [switch]$SansQuestion)
$ErrorActionPreference = 'Stop'
$ici = Split-Path -Parent $MyInvocation.MyCommand.Path
$source = Join-Path (Split-Path -Parent $ici) 'mods'
$sep = [IO.Path]::DirectorySeparatorChar

function Dire($t, $c = 'Gray') { Write-Host "  $t" -ForegroundColor $c }
function Fin($t) { Write-Host ''; Dire $t 'Red'; exit 1 }
function Voir($p) { [bool]($p -and [IO.Directory]::Exists($p)) }

Write-Host ''
Dire '=============================================' 'Magenta'
Dire ' ViceTV 2.5 : YouTube et Twitch dans GTA VI' 'White'
Dire ' créé par xolde' 'White'
Dire '=============================================' 'Magenta'
Write-Host ''

$fichiers = 'ViceTV.asi', 'ViceTV/tools/yt-dlp.exe', 'ViceTV/tools/ffmpeg.exe', 'ViceTV/tools/deno.exe'
foreach ($f in $fichiers) {
    if (-not [IO.File]::Exists((Join-Path $source $f))) {
        Fin "Il manque $f. Fais d'abord clic droit sur le zip, puis « Extraire tout », et relance Installer.bat depuis le dossier extrait. Si c'est déjà fait, ton antivirus a peut-être retiré ce fichier."
    }
}

# Le jeu garde ses mods ouverts : il doit être fermé
while ($true) {
    $jeu = @(Get-Process -Name 'game_scarlett_master', 'vodka', 'larp', 'victory', 'darner' -ErrorAction SilentlyContinue)
    if (-not $jeu.Count) { break }
    if ($SansQuestion) { Fin 'Le jeu est ouvert. Ferme-le et relance.' }
    Dire 'Le jeu est ouvert. Ferme-le, puis appuie sur Entrée ici.' 'Yellow'
    [void](Read-Host)
}

# ---- Où est le jeu ?
$trouves = New-Object System.Collections.Generic.List[string]
function Ajouter($d, [switch]$Neuf) {  # Neuf : le jeu est là, mais son dossier mods n'est pas encore créé
    if (-not $Neuf -and -not (Voir $d)) { return }
    $d = [IO.Path]::GetFullPath($d).TrimEnd('\', '/')
    foreach ($t in $trouves) { if ($t -ieq $d) { return } }
    $trouves.Add($d)
}
function Fouiller($racine, $fond) {
    $exclus = 'Windows', 'AppData', '$Recycle.Bin', 'System Volume Information', 'ProgramData', 'node_modules', 'WinSxS'
    $file = New-Object System.Collections.Generic.Queue[object]
    $file.Enqueue(@($racine, 0))
    while ($file.Count) {
        $d, $n = $file.Dequeue()
        if ([IO.File]::Exists((Join-Path $d 'vodka.exe'))) { Ajouter (Join-Path $d 'mods') -Neuf }
        if ([IO.File]::Exists((Join-Path $d 'larp.exe'))) {
            $haut = [IO.Path]::GetDirectoryName($d)
            if ($haut -and [IO.Path]::GetFileName($d) -ieq 'bin' -and (Voir (Join-Path $haut 'mods'))) { Ajouter (Join-Path $haut 'mods') }
            else { Ajouter (Join-Path $d 'mods') -Neuf }
        }
        if ($n -ge $fond) { continue }
        try { $sous = [IO.Directory]::GetDirectories($d) } catch { continue }
        foreach ($s in $sous) {
            if ($exclus -contains [IO.Path]::GetFileName($s)) { continue }
            try { if ([IO.File]::GetAttributes($s) -band [IO.FileAttributes]::ReparsePoint) { continue } } catch { continue }
            $file.Enqueue(@($s, ($n + 1)))
        }
    }
}
function Choisir {
    Dire 'Choisis le dossier de ton jeu, celui où se trouve vodka.exe (ou son dossier « mods »).' 'Yellow'
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $b = New-Object System.Windows.Forms.FolderBrowserDialog
        $b.Description = "ViceTV : choisis le dossier de ton jeu, celui où se trouve vodka.exe"
        if ($b.ShowDialog() -eq 'OK') { return $b.SelectedPath }
        return $null
    } catch { return (Read-Host '  Colle ici le chemin de ce dossier').Trim('"', ' ') }
}

if ($Dossier) { Ajouter $Dossier }
else {
    Dire 'Recherche du jeu...'
    if ($env:LOCALAPPDATA) {
        foreach ($p in 'VODKA', 'larp', 'victory', 'darner') { Ajouter (Join-Path (Join-Path $env:LOCALAPPDATA $p) 'mods') }
    }
    if ($env:LOCALAPPDATA -and [IO.File]::Exists((Join-Path $env:LOCALAPPDATA 'VODKA/vodka.exe'))) { Ajouter (Join-Path $env:LOCALAPPDATA 'VODKA/mods') -Neuf }
    if ($env:LARP_MODS_DIR) { Ajouter $env:LARP_MODS_DIR }
    if ($env:APPDATA) {
        $cfg = Join-Path (Join-Path $env:APPDATA 'app.skuza.vodka') 'launcher-config.json'
        if ([IO.File]::Exists($cfg)) { try { Ajouter ([IO.File]::ReadAllText($cfg) | ConvertFrom-Json).paths.modsDir } catch { } }
    }
    foreach ($r in $(if ($Chercher) { $Chercher } else { @($env:USERPROFILE) })) { if (Voir $r) { Fouiller $r 5 } }
}
function Prets { @($trouves | Where-Object { [IO.File]::Exists((Join-Path $_ 'ViceHook.dll')) }) }
function Demander($liste, $autre) {  # rend un dossier, ou rien s'il n'est pas dans la liste
    if ($SansQuestion) { return $liste[0] }
    if ($liste.Count -eq 1) {
        Dire "Jeu trouvé : $([IO.Path]::GetDirectoryName($liste[0]))" 'White'
        if ((Read-Host "  C'est bien celui où tu joues ? (O/N, Entrée = oui)").Trim() -notmatch '^[nN]') { return $liste[0] }
        return $null
    }
    Dire 'Plusieurs jeux trouvés. Lequel est le tien ?' 'Yellow'
    for ($i = 0; $i -lt $liste.Count; $i++) { Dire "  $($i + 1). $([IO.Path]::GetDirectoryName($liste[$i]))" 'White' }
    Dire "  0. $autre" 'White'
    while ($true) {
        $n = 0
        if ([int]::TryParse((Read-Host "  Ton choix (0 à $($liste.Count))"), [ref]$n) -and $n -ge 0 -and $n -le $liste.Count) { break }
    }
    if ($n) { return $liste[$n - 1] }
    return $null
}
$cible = $null
$avec = @(Prets)
if ($avec.Count -eq 1) { $cible = $avec[0] }  # ViceHook y est : c'est le bon
elseif ($Dossier -and $trouves.Count) { $cible = $trouves[0] }
elseif ($trouves.Count) {
    $liste = $(if ($avec.Count) { $avec } else { @($trouves) })
    $cible = Demander @($liste) 'Un autre'
}
if (-not $cible -and -not $Dossier) {
    $vus = @($trouves)
    if (-not $Chercher) {
        Dire 'Je regarde sur tes disques (une minute ou deux)...'
        foreach ($d in [IO.DriveInfo]::GetDrives()) { if ($d.DriveType -eq 'Fixed' -and $d.IsReady) { Fouiller $d.RootDirectory.FullName 4 } }
    }
    $reste = @($trouves | Where-Object { $vus -notcontains $_ })
    if ($reste.Count) { $cible = Demander $reste 'Je choisis le dossier moi-même' }
    if (-not $cible -and -not $SansQuestion) { $cible = Choisir }
    if (-not $cible) { Fin "Aucun dossier choisi : rien n'a été installé." }
}
if ($cible -and -not (Voir $cible) -and $trouves -contains $cible) { [void][IO.Directory]::CreateDirectory($cible) }
if (-not (Voir $cible)) { Fin "Aucun dossier choisi : rien n'a été installé." }
# le dossier du jeu au lieu de son dossier mods ?
if ([IO.Path]::GetFileName($cible.TrimEnd('\', '/')) -ine 'mods') {
    if ([IO.File]::Exists((Join-Path $cible 'vodka.exe'))) { [void][IO.Directory]::CreateDirectory((Join-Path $cible 'mods')) }
    if (Voir (Join-Path $cible 'mods')) { $cible = Join-Path $cible 'mods' }
    elseif (-not [IO.File]::Exists((Join-Path $cible 'ViceHook.dll'))) { Fin "Ce n'est pas le dossier du jeu : je n'y vois ni vodka.exe, ni dossier mods. Rien n'a été installé." }
}
if ([IO.Path]::GetFullPath($cible).TrimEnd('\', '/') -ieq [IO.Path]::GetFullPath($source).TrimEnd('\', '/')) { Fin "C'est le dossier du zip, pas celui du jeu." }

# ---- ViceHook, dont ViceTV a besoin : proposé s'il manque ou s'il est trop vieux, jamais remplacé sans demander
function Numero($p) {
    $v = [Diagnostics.FileVersionInfo]::GetVersionInfo($p)
    New-Object Version $v.FileMajorPart, $v.FileMinorPart, $v.FileBuildPart
}
function Oui($q) {
    if ($SansQuestion) { return $true }
    return ((Read-Host "  $q (O/N, Entrée = oui)").Trim() -notmatch '^[nN]')
}
$notre = Join-Path (Join-Path $ici 'ViceHook') 'ViceHook.dll'
$leur = Join-Path $cible 'ViceHook.dll'
$minimum = New-Object Version 0, 29, 2
$mettre = $false
$pret = $true
if ([IO.File]::Exists($leur)) {
    $n = Numero $leur
    if ($n -gt (New-Object Version 0, 0, 0) -and $n -lt $minimum) {
        Dire "Ton ViceHook est trop vieux ($n) : ViceTV a besoin du $minimum ou plus récent." 'Yellow'
        $mettre = Oui 'Le mettre à jour maintenant ? Ton ancien fichier sera gardé'
        $pret = $mettre
    } else { Dire 'ViceHook est déjà là, je le laisse comme il est.' 'DarkGray' }
} elseif ([IO.File]::Exists("$leur.disabled") -or [IO.File]::Exists("$leur.off")) {
    Dire "ViceHook est là, mais désactivé : réactive-le dans le lanceur du jeu (page Mods), sinon ViceTV ne démarre pas." 'Yellow'
    $pret = $false
} else {
    Dire "ViceHook n'est pas installé. ViceTV en a besoin pour marcher." 'Yellow'
    $mettre = Oui "L'installer en même temps ?"
    $pret = $mettre
}
if ($mettre) {
    if (-not [IO.File]::Exists($notre)) { Fin "ViceHook manque dans le zip : ton antivirus l'a peut-être retiré. Prends-le ici : https://github.com/0x000NULL/vicehook/releases" }
    try {
        if ([IO.File]::Exists($leur)) { Move-Item -LiteralPath $leur -Destination "$leur.ancien" -Force }
        Copy-Item -LiteralPath $notre -Destination $leur -Force
        if ((Get-FileHash -LiteralPath $notre).Hash -ne (Get-FileHash -LiteralPath $leur).Hash) { throw 'fichier mal copié.' }
    } catch { Fin "ViceHook n'a pas pu être installé : $($_.Exception.Message) Vérifie que le jeu est fermé et que ton antivirus n'a rien bloqué, puis relance." }
    Dire 'ViceHook 0.29.2 est installé.' 'Green'
}

# ---- Copie, puis vérification. Les réglages et les favoris déjà là ne sont pas touchés.
Dire "Installation dans : $cible" 'Cyan'
try {
    foreach ($f in [IO.Directory]::GetFiles($source, '*', 'AllDirectories')) {
        $nom = $f.Substring($source.Length).TrimStart('\', '/')
        $vers = Join-Path $cible $nom
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($vers))
        Copy-Item -LiteralPath $f -Destination $vers -Force
        if ((Get-FileHash -LiteralPath $f).Hash -ne (Get-FileHash -LiteralPath $vers).Hash) { throw "$nom a été mal copié" }
        Dire "  $nom" 'DarkGray'
    }
} catch { Fin "La copie a échoué : $($_.Exception.Message) Vérifie que le jeu est fermé et que ton antivirus n'a rien bloqué, puis relance." }
foreach ($x in 'disabled', 'off') {  # une ancienne version désactivée dans le lanceur
    $v = Join-Path $cible "ViceTV.asi.$x"
    if ([IO.File]::Exists($v)) { [IO.File]::Delete($v) }
}

Write-Host ''
Dire 'ViceTV est installé !' 'Green'
if ($pret) { Dire 'Lance le jeu, charge ta partie et appuie sur F5.' 'White' }
else { Dire "Il ne démarrera pas tant que ViceHook n'est pas prêt : relance Installer.bat quand tu veux." 'Yellow' }
exit 0
