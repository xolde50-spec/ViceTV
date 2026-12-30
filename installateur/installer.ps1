# ViceTV 4.0, créé par xolde : copie le mod dans le dossier "mods" du jeu, et ViceHook s'il manque.
param([string]$Dossier, [string[]]$Chercher, [switch]$SansQuestion, [string]$Langue)
$ErrorActionPreference = 'Stop'
$ici = Split-Path -Parent $MyInvocation.MyCommand.Path
$source = Join-Path (Split-Path -Parent $ici) 'mods'
$sep = [IO.Path]::DirectorySeparatorChar

# ---- La langue du mod : l'anglais de base. L'installateur, lui, parle anglais ou français.
$langues = @(@('en', 'English'), @('fr', 'Français'), @('es', 'Español'), @('de', 'Deutsch'), @('pt', 'Português (Brasil)'), @('it', 'Italiano'), @('pl', 'Polski'),
    @('ru', 'Russian / Русский'), @('tr', 'Türkçe'), @('zh', 'Chinese / 简体中文'), @('ja', 'Japanese / 日本語'), @('ko', 'Korean / 한국어'))
$code = ''  # vide : rien n'est choisi, on garde celle déjà réglée, sinon l'anglais
function Trouver($t) {
    foreach ($l in $langues) { if ($t.Length -ge 2 -and $l[0] -ieq $t.Substring(0, 2)) { return $l[0] } }
    return ''
}
if ($Langue) { $code = Trouver $Langue }
elseif (-not $SansQuestion) {
    Write-Host ''
    Write-Host '  Language' -ForegroundColor White
    for ($i = 0; $i -lt $langues.Count; $i++) { Write-Host ('  {0,4}. {1}' -f ($i + 1), $langues[$i][1]) }
    while ($true) {
        $c = (Read-Host '  1 to 12  (Enter = English, or the one you already use)').Trim()
        if (-not $c) { break }
        $n = 0
        if ([int]::TryParse($c, [ref]$n)) { if ($n -ge 1 -and $n -le $langues.Count) { $code = $langues[$n - 1][0]; break } }
        else { $code = Trouver $c; if ($code) { break } }
    }
}
$enFr = $code -eq 'fr'
function L($fr, $en) { if ($enFr) { $fr } else { $en } }
function Dire($t, $c = 'Gray') { Write-Host "  $t" -ForegroundColor $c }
function Fin($t) { Write-Host ''; Dire $t 'Red'; exit 1 }
function Voir($p) { [bool]($p -and [IO.Directory]::Exists($p)) }

Write-Host ''
Dire '=============================================' 'Magenta'
Dire (L ' ViceTV 4.0 : YouTube et Twitch dans GTA VI' ' ViceTV 4.0: YouTube and Twitch in GTA VI') 'White'
Dire (L ' créé par xolde' ' made by xolde') 'White'
Dire '=============================================' 'Magenta'
Write-Host ''

$fichiers = 'ViceTV.asi', 'ViceTV/tools/yt-dlp.zip', 'ViceTV/tools/ffmpeg.exe', 'ViceTV/tools/vicetv-js.exe'
foreach ($f in $fichiers) {
    if (-not [IO.File]::Exists((Join-Path $source $f))) {
        Fin (L "Il manque $f. Fais d'abord clic droit sur le zip, puis « Extraire tout », et relance Installer.bat depuis le dossier extrait. Si c'est déjà fait, ton antivirus a peut-être retiré ce fichier." "$f is missing. First right-click the zip, choose Extract All, then run Installer.bat from the extracted folder. If you already did, your antivirus may have removed this file.")
    }
}

# Le jeu garde ses mods ouverts : il doit être fermé
while ($true) {
    $jeu = @(Get-Process -Name 'game_scarlett_master', 'tequila', 'tequila-native', 'vodka', 'vodka-native', 'vodka-continued', 'hustler', 'larp', 'victory', 'darner' -ErrorAction SilentlyContinue)
    if (-not $jeu.Count) { break }
    if ($SansQuestion) { Fin (L 'Le jeu est ouvert. Ferme-le et relance.' 'The game is open. Close it and start again.') }
    Dire (L 'Le jeu est ouvert. Ferme-le, puis appuie sur Entrée ici.' 'The game is open. Close it, then press Enter here.') 'Yellow'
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
$lanceurs = 'tequila.exe', 'vodka-continued.exe', 'vodka.exe'  # ceux qui ont leur dossier mods juste à côté
function EstJeu($d) {
    foreach ($x in $lanceurs) { if ([IO.File]::Exists((Join-Path $d $x))) { return $true } }
    return $false
}
function Fouiller($racine, $fond) {
    $exclus = 'Windows', 'AppData', '$Recycle.Bin', 'System Volume Information', 'ProgramData', 'node_modules', 'WinSxS'
    $file = New-Object System.Collections.Generic.Queue[object]
    $file.Enqueue(@($racine, 0))
    while ($file.Count) {
        $d, $n = $file.Dequeue()
        $jeuIci = EstJeu $d
        if ($jeuIci) { Ajouter (Join-Path $d 'mods') -Neuf }
        if ([IO.File]::Exists((Join-Path $d 'larp.exe'))) {
            $haut = [IO.Path]::GetDirectoryName($d)
            if ($haut -and [IO.Path]::GetFileName($d) -ieq 'bin' -and (Voir (Join-Path $haut 'mods'))) { Ajouter (Join-Path $haut 'mods') }
            else { Ajouter (Join-Path $d 'mods') -Neuf }
        }
        if ($n -ge $fond) { continue }
        try { $sous = [IO.Directory]::GetDirectories($d) } catch { continue }
        foreach ($s in $sous) {
            if ($exclus -contains [IO.Path]::GetFileName($s)) { continue }
            if ($jeuIci -and [IO.Path]::GetFileName($s) -ieq 'native') { continue }  # Tequila y garde un second tequila.exe, sans mods
            try { if ([IO.File]::GetAttributes($s) -band [IO.FileAttributes]::ReparsePoint) { continue } } catch { continue }
            $file.Enqueue(@($s, ($n + 1)))
        }
    }
}
function Choisir {
    Dire (L 'Choisis le dossier de ton jeu, celui où se trouve tequila.exe, vodka.exe ou vodka-continued.exe (ou son dossier « mods »).' 'Choose your game folder, the one with tequila.exe, vodka.exe or vodka-continued.exe in it (or its mods folder).') 'Yellow'
    try {
        Add-Type -AssemblyName System.Windows.Forms
        $b = New-Object System.Windows.Forms.FolderBrowserDialog
        $b.Description = (L "ViceTV : choisis le dossier de ton jeu, celui où se trouve tequila.exe, vodka.exe ou vodka-continued.exe" "ViceTV: choose your game folder, the one with tequila.exe, vodka.exe or vodka-continued.exe in it")
        if ($b.ShowDialog() -eq 'OK') { return $b.SelectedPath }
        return $null
    } catch { return (Read-Host (L '  Colle ici le chemin de ce dossier' '  Paste the path of that folder here')).Trim('"', ' ') }
}

if ($Dossier) { Ajouter $Dossier }
else {
    Dire (L 'Recherche du jeu...' 'Looking for the game...')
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
        Dire "$(L 'Jeu trouvé :' 'Game found:') $([IO.Path]::GetDirectoryName($liste[0]))" 'White'
        if ((Read-Host (L "  C'est bien celui où tu joues ? (O/N, Entrée = oui)" "  Is this the one you play on? (Y/N, Enter = yes)")).Trim() -notmatch '^[nN]') { return $liste[0] }
        return $null
    }
    Dire (L 'Plusieurs jeux trouvés. Lequel est le tien ?' 'Several games found. Which one is yours?') 'Yellow'
    for ($i = 0; $i -lt $liste.Count; $i++) { Dire "  $($i + 1). $([IO.Path]::GetDirectoryName($liste[$i]))" 'White' }
    Dire "  0. $autre" 'White'
    while ($true) {
        $n = 0
        if ([int]::TryParse((Read-Host (L "  Ton choix (0 à $($liste.Count))" "  Your choice (0 to $($liste.Count))")), [ref]$n) -and $n -ge 0 -and $n -le $liste.Count) { break }
    }
    if ($n) { return $liste[$n - 1] }
    return $null
}
$cible = $null
$avec = @(Prets)
if ($avec.Count -eq 1 -and $trouves.Count -eq 1) { $cible = $avec[0] }  # un seul jeu, et ViceHook y est : c'est le bon
elseif ($Dossier -and $trouves.Count) { $cible = $trouves[0] }
elseif ($trouves.Count) {
    $liste = @($avec) + @($trouves | Where-Object { $avec -notcontains $_ })  # ceux qui ont déjà ViceHook d'abord
    $cible = Demander @($liste) (L 'Un autre' 'Another one')
}
if (-not $cible -and -not $Dossier) {
    $vus = @($trouves)
    if (-not $Chercher) {
        Dire (L 'Je regarde sur tes disques (une minute ou deux)...' 'Looking on your drives (a minute or two)...')
        foreach ($d in [IO.DriveInfo]::GetDrives()) { if ($d.DriveType -eq 'Fixed' -and $d.IsReady) { Fouiller $d.RootDirectory.FullName 4 } }
    }
    $reste = @($trouves | Where-Object { $vus -notcontains $_ })
    if ($reste.Count) { $cible = Demander $reste (L 'Je choisis le dossier moi-même' 'I will choose the folder myself') }
    if (-not $cible -and -not $SansQuestion) { $cible = Choisir }
    if (-not $cible) { Fin (L "Aucun dossier choisi : rien n'a été installé." "No folder chosen: nothing was installed.") }
}
if ($cible -and -not (Voir $cible) -and $trouves -contains $cible) { [void][IO.Directory]::CreateDirectory($cible) }
if (-not (Voir $cible)) { Fin (L "Aucun dossier choisi : rien n'a été installé." "No folder chosen: nothing was installed.") }
# le dossier du jeu au lieu de son dossier mods ?
$haut = [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($cible).TrimEnd('\', '/'))
if ([IO.Path]::GetFileName($cible.TrimEnd('\', '/')) -ieq 'native' -and $haut -and (EstJeu $haut)) { $cible = $haut }  # le sous-dossier de Tequila : le jeu est juste au-dessus
if ([IO.Path]::GetFileName($cible.TrimEnd('\', '/')) -ine 'mods') {
    if (EstJeu $cible) { [void][IO.Directory]::CreateDirectory((Join-Path $cible 'mods')) }
    if (Voir (Join-Path $cible 'mods')) { $cible = Join-Path $cible 'mods' }
    elseif (-not [IO.File]::Exists((Join-Path $cible 'ViceHook.dll'))) { Fin (L "Ce n'est pas le dossier du jeu : je n'y vois ni tequila.exe, ni vodka.exe, ni vodka-continued.exe, ni dossier mods. Rien n'a été installé." "This is not the game folder: no tequila.exe, vodka.exe or vodka-continued.exe, and no mods folder in it. Nothing was installed.") }
}
if ([IO.Path]::GetFullPath($cible).TrimEnd('\', '/') -ieq [IO.Path]::GetFullPath($source).TrimEnd('\', '/')) { Fin (L "C'est le dossier du zip, pas celui du jeu." "This is the zip folder, not the game folder.") }

# ---- ViceHook, dont ViceTV a besoin : proposé s'il manque ou s'il est trop vieux, jamais remplacé sans demander
function Numero($p) {
    $v = [Diagnostics.FileVersionInfo]::GetVersionInfo($p)
    New-Object Version $v.FileMajorPart, $v.FileMinorPart, $v.FileBuildPart
}
function Oui($q) {
    if ($SansQuestion) { return $true }
    return ((Read-Host "  $q $(L '(O/N, Entrée = oui)' '(Y/N, Enter = yes)')").Trim() -notmatch '^[nN]')
}
$notre = Join-Path (Join-Path $ici 'ViceHook') 'ViceHook.dll'
$leur = Join-Path $cible 'ViceHook.dll'
$minimum = New-Object Version 0, 29, 2
$mettre = $false
$pret = $true
if ([IO.File]::Exists($leur)) {
    $n = Numero $leur
    if ($n -gt (New-Object Version 0, 0, 0) -and $n -lt $minimum) {
        Dire (L "Ton ViceHook est trop vieux ($n) : ViceTV a besoin du $minimum ou plus récent." "Your ViceHook is too old ($n): ViceTV needs $minimum or newer.") 'Yellow'
        $mettre = Oui (L 'Le mettre à jour maintenant ? Ton ancien fichier sera gardé' 'Update it now? Your old file will be kept')
        $pret = $mettre
    } else { Dire (L 'ViceHook est déjà là, je le laisse comme il est.' 'ViceHook is already there, left as it is.') 'DarkGray' }
} elseif ([IO.File]::Exists("$leur.disabled") -or [IO.File]::Exists("$leur.off")) {
    Dire (L "ViceHook est là, mais désactivé : réactive-le dans le lanceur du jeu (page Mods), sinon ViceTV ne démarre pas." "ViceHook is there but disabled: enable it in the game launcher (Mods page), or ViceTV will not start.") 'Yellow'
    $pret = $false
} else {
    Dire (L "ViceHook n'est pas installé. ViceTV en a besoin pour marcher." "ViceHook is not installed. ViceTV needs it to work.") 'Yellow'
    $mettre = Oui (L "L'installer en même temps ?" "Install it too?")
    $pret = $mettre
}
if ($mettre) {
    if (-not [IO.File]::Exists($notre)) { Fin (L "ViceHook manque dans le zip : ton antivirus l'a peut-être retiré. Prends-le ici : https://github.com/0x000NULL/vicehook/releases" "ViceHook is missing from the zip: your antivirus may have removed it. Get it here: https://github.com/0x000NULL/vicehook/releases") }
    try {
        if ([IO.File]::Exists($leur)) { Move-Item -LiteralPath $leur -Destination "$leur.ancien" -Force }
        Copy-Item -LiteralPath $notre -Destination $leur -Force
        if ((Get-FileHash -LiteralPath $notre).Hash -ne (Get-FileHash -LiteralPath $leur).Hash) { throw (L 'fichier mal copié.' 'bad copy.') }
    } catch { Fin (L "ViceHook n'a pas pu être installé : $($_.Exception.Message) Vérifie que le jeu est fermé et que ton antivirus n'a rien bloqué, puis relance." "ViceHook could not be installed: $($_.Exception.Message) Check that the game is closed and that your antivirus blocked nothing, then start again.") }
    Dire (L 'ViceHook 0.29.2 est installé.' 'ViceHook 0.29.2 is installed.') 'Green'
}

# ---- Une autre copie de ViceTV dans ce jeu ? VISE range les mods dans « plugins » : les deux tourneraient ensemble.
$jeuDir = [IO.Path]::GetDirectoryName([IO.Path]::GetFullPath($cible).TrimEnd('\', '/'))
foreach ($d in 'plugins', 'mods', 'scripts', '') {
    $autre = $(if ($d) { Join-Path $jeuDir $d } else { $jeuDir })
    $double = Join-Path $autre 'ViceTV.asi'
    if ($autre.TrimEnd('\', '/') -ieq [IO.Path]::GetFullPath($cible).TrimEnd('\', '/') -or -not [IO.File]::Exists($double)) { continue }
    try {
        # ses réglages, favoris et historique viennent avec, s'il n'y en a pas déjà ici
        $la = Join-Path $autre 'ViceTV'; $ici2 = Join-Path $cible 'ViceTV'
        if (Voir $la) {
            [void][IO.Directory]::CreateDirectory($ici2)
            foreach ($f in [IO.Directory]::GetFiles($la)) {
                $v = Join-Path $ici2 ([IO.Path]::GetFileName($f))
                if ([IO.Path]::GetExtension($f) -in '.ini', '.txt' -and -not [IO.File]::Exists($v)) { Copy-Item -LiteralPath $f -Destination $v }
            }
        }
        Move-Item -LiteralPath $double -Destination "$double.old" -Force
        Dire (L "Une autre copie de ViceTV était dans « $(Split-Path -Leaf $autre) » : mise de côté (ViceTV.asi.old). Deux copies se gênent." "Another copy of ViceTV was in ""$(Split-Path -Leaf $autre)"": set aside (ViceTV.asi.old). Two copies get in each other's way.") 'Yellow'
    } catch { Dire (L "Supprime $double : deux copies de ViceTV se gênent." "Delete $double : two copies of ViceTV get in each other's way.") 'Yellow' }
}
if ([IO.File]::Exists((Join-Path $jeuDir 'vise_core.dll'))) {
    Dire (L 'VISE est installé : garde ViceTV et ViceHook dans « mods ». Tes autres mods peuvent rester dans « plugins » (VISE 0.9.9 ou plus récent).' 'VISE is installed: keep ViceTV and ViceHook in "mods". Your other mods can stay in "plugins" (VISE 0.9.9 or newer).') 'Yellow'
}

# ---- Copie, puis vérification. Les réglages et les favoris déjà là ne sont pas touchés.
Dire "$(L 'Installation dans :' 'Installing in:') $cible" 'Cyan'
try {
    foreach ($f in [IO.Directory]::GetFiles($source, '*', 'AllDirectories')) {
        $nom = $f.Substring($source.Length).TrimStart('\', '/')
        $vers = Join-Path $cible $nom
        [void][IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($vers))
        Copy-Item -LiteralPath $f -Destination $vers -Force
        if ((Get-FileHash -LiteralPath $f).Hash -ne (Get-FileHash -LiteralPath $vers).Hash) { throw (L "$nom a été mal copié." "$nom was not copied well.") }
        Dire "  $nom" 'DarkGray'
    }
} catch { Fin (L "La copie a échoué : $($_.Exception.Message) Vérifie que le jeu est fermé et que ton antivirus n'a rien bloqué, puis relance." "The copy failed: $($_.Exception.Message) Check that the game is closed and that your antivirus blocked nothing, then start again.") }
# yt-dlp est déplié ici, une fois : il démarre alors bien plus vite. Si ça rate, le mod s'en charge au lancement du jeu.
$outils = Join-Path (Join-Path $cible 'ViceTV') 'tools'
try {
    $archive = Join-Path $outils 'yt-dlp.zip'; $neuf = Join-Path $outils 'yt-dlp.neuf'; $final = Join-Path $outils 'yt-dlp'
    foreach ($d in $neuf) { if (Voir $d) { [IO.Directory]::Delete($d, $true) } }
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    [IO.Compression.ZipFile]::ExtractToDirectory($archive, $neuf)
    if (-not [IO.File]::Exists((Join-Path $neuf 'yt-dlp.exe'))) { throw 'yt-dlp' }
    if (Voir $final) { [IO.Directory]::Delete($final, $true) }
    [IO.Directory]::Move($neuf, $final)
    [IO.File]::Delete($archive)
    $ancien = Join-Path $outils 'yt-dlp.exe'  # celui des versions d'avant
    if ([IO.File]::Exists($ancien)) { [IO.File]::Delete($ancien) }
} catch { }
$deno = Join-Path $outils 'deno.exe'  # remplacé par vicetv-js.exe, cent fois plus petit
try { if ([IO.File]::Exists($deno)) { [IO.File]::Delete($deno) } } catch { }
# la langue, dans les réglages du mod ; le reste du fichier ne bouge pas
$ini = Join-Path (Join-Path $cible 'ViceTV') 'ViceTV.ini'
try {
    $avant = @(if ([IO.File]::Exists($ini)) { [IO.File]::ReadAllLines($ini) })
    if (-not $code) { foreach ($l in $avant) { if ($l -match '^\s*(langue|language)\s*=\s*(\w+)') { $code = Trouver $Matches[2] } } }
    if (-not $code) { $code = 'en' }
    $lignes = @($avant | Where-Object { $_ -notmatch '^\s*(langue|language)\s*=' })
    [IO.File]::WriteAllLines($ini, [string[]](@("langue=$code") + $lignes), (New-Object Text.UTF8Encoding $false))
} catch { }
foreach ($x in 'disabled', 'off') {  # une ancienne version désactivée dans le lanceur
    $v = Join-Path $cible "ViceTV.asi.$x"
    if ([IO.File]::Exists($v)) { [IO.File]::Delete($v) }
}

Write-Host ''
Dire (L 'ViceTV est installé !' 'ViceTV is installed!') 'Green'
if ($pret) { Dire (L 'Lance le jeu et charge ta partie. Sors ton téléphone et choisis ViceTV, ou appuie sur F5.' 'Start the game and load your save. Take out your phone and choose ViceTV, or press F5.') 'White' }
else { Dire (L "Il ne démarrera pas tant que ViceHook n'est pas prêt : relance Installer.bat quand tu veux." "It will not start until ViceHook is ready: run Installer.bat again whenever you want.") 'Yellow' }
exit 0
