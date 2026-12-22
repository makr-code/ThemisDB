param(
    [Parameter(Mandatory = $true)]
    [string]$Version,

    [Parameter(Mandatory = $true)]
    [string]$InstallerUrl,

    [Parameter(Mandatory = $true)]
    [string]$InstallerSha256,

    [ValidateSet("zip", "msi")]
    [string]$InstallerType = "zip",

    [string]$PackageIdentifier = "ThemisDB.ThemisDB",
    [string]$PackageName = "ThemisDB",
    [string]$Publisher = "ThemisDB Team",
    [string]$PublisherUrl = "https://github.com/makr-code/ThemisDB",
    [string]$PublisherSupportUrl = "https://github.com/makr-code/ThemisDB/issues",
    [string]$PackageUrl = "https://github.com/makr-code/ThemisDB",
    [string]$Moniker = "themisdb",
    [string]$License = "MIT",
    [string]$ShortDescription = "Multi-model database system with ACID transactions",
    [string]$PortableRelativeFilePath = "bin\themis_server.exe",
    [string]$InstallerArchivePath = "",
    [string]$PortableCommandAlias = "themis_server",
    [string[]]$PackageDependencies = @(),
    [string]$ReleaseNotes = "",
    [switch]$IncludeGermanLocale,
    [string]$GermanShortDescription = "Multi-Modell-Datenbanksystem mit ACID-Transaktionen",
    [string]$GermanReleaseNotes = "",
    [string]$OutputRoot = "packaging/winget/manifests",
    # JSON produced by scripts/release/resolve_release_metadata.py. When supplied,
    # publisher/project URLs, license, description, release notes and tags are taken
    # from GitHub/repository metadata unless the caller passed an explicit parameter.
    [string]$MetadataPath = ""
)

$ErrorActionPreference = "Stop"
Set-StrictMode -Version Latest

function Assert-VersionFormat {
    param([string]$Value)

    if ($Value -notmatch '^\d+\.\d+\.\d+([-.][0-9A-Za-z.-]+)?$') {
        throw "Version '$Value' has invalid format. Expected MAJOR.MINOR.PATCH[-suffix]."
    }
}

function Assert-Sha256Format {
    param([string]$Value)

    if ($Value -notmatch '^[A-Fa-f0-9]{64}$') {
        throw "InstallerSha256 must be a 64 character hexadecimal SHA256 string."
    }
}

function Get-ZipRootFolderName {
    param([string]$Url)

    try {
        $uri = [System.Uri]::new($Url)
    } catch {
        throw "InstallerUrl '$Url' is not a valid absolute URL."
    }

    $fileName = [System.IO.Path]::GetFileName($uri.AbsolutePath)
    if ([string]::IsNullOrWhiteSpace($fileName)) {
        throw "InstallerUrl '$Url' does not contain a ZIP file name."
    }

    $rootName = [System.IO.Path]::GetFileNameWithoutExtension($fileName)
    if ([string]::IsNullOrWhiteSpace($rootName)) {
        throw "InstallerUrl '$Url' does not yield a valid ZIP root folder name."
    }

    return $rootName
}

function ConvertTo-YamlScalar {
    param([string]$Value)

    if ($null -eq $Value) {
        return "''"
    }

    $escaped = $Value.Replace("'", "''")
    return "'$escaped'"
}

function ConvertTo-YamlBlock {
    param([string]$Value)

    if ([string]::IsNullOrWhiteSpace($Value)) {
        return "''"
    }

    $normalized = ($Value -replace "`r`n", "`n") -replace "`r", "`n"
    $lines = $normalized -split "`n"
    $indented = $lines | ForEach-Object { "  $_" }
    return "|-`n" + ($indented -join "`n")
}

function Get-RequiredMetadataValue {
    param($Metadata, [string]$Name)

    $property = $Metadata.PSObject.Properties[$Name]
    if ($null -eq $property -or [string]::IsNullOrWhiteSpace([string]$property.Value)) {
        throw "Release metadata '$MetadataPath' is missing required field '$Name'."
    }
    return [string]$property.Value
}

function Assert-HttpsUrl {
    param([string]$Name, [string]$Value)

    $uri = $null
    if (-not [System.Uri]::TryCreate($Value, [System.UriKind]::Absolute, [ref]$uri) -or $uri.Scheme -notin @('https', 'http')) {
        throw "Release metadata field '$Name' is not a valid http(s) URL: '$Value'."
    }
}

Assert-VersionFormat -Value $Version
Assert-Sha256Format -Value $InstallerSha256

$repositoryUrl = "https://github.com/makr-code/ThemisDB"
$licenseUrlOverride = ""
$releaseNotesUrlOverride = ""
$copyrightOverride = ""
$metadataTags = @()
if (-not [string]::IsNullOrWhiteSpace($MetadataPath)) {
    if (-not (Test-Path -LiteralPath $MetadataPath -PathType Leaf)) {
        throw "Release metadata file not found: $MetadataPath"
    }
    try {
        $metadata = Get-Content -LiteralPath $MetadataPath -Raw | ConvertFrom-Json
    } catch {
        throw "Release metadata file '$MetadataPath' is not valid JSON: $($_.Exception.Message)"
    }
    $metadataVersion = Get-RequiredMetadataValue -Metadata $metadata -Name 'version'
    if ($metadataVersion -ne $Version.TrimStart('v')) {
        throw "Release metadata version '$metadataVersion' does not match requested version '$Version'."
    }
    $repositoryUrl = Get-RequiredMetadataValue -Metadata $metadata -Name 'repository_url'
    $values = @{
        Publisher           = Get-RequiredMetadataValue -Metadata $metadata -Name 'publisher'
        PublisherUrl        = Get-RequiredMetadataValue -Metadata $metadata -Name 'publisher_url'
        PublisherSupportUrl = Get-RequiredMetadataValue -Metadata $metadata -Name 'publisher_support_url'
        PackageUrl          = Get-RequiredMetadataValue -Metadata $metadata -Name 'homepage'
        License             = Get-RequiredMetadataValue -Metadata $metadata -Name 'license'
        ShortDescription    = Get-RequiredMetadataValue -Metadata $metadata -Name 'description'
    }
    foreach ($name in @('PublisherUrl', 'PublisherSupportUrl', 'PackageUrl')) {
        Assert-HttpsUrl -Name $name -Value $values[$name]
    }
    foreach ($entry in $values.GetEnumerator()) {
        if (-not $PSBoundParameters.ContainsKey($entry.Key)) {
            Set-Variable -Name $entry.Key -Value $entry.Value
        }
    }
    $licenseUrlOverride = Get-RequiredMetadataValue -Metadata $metadata -Name 'license_url'
    $releaseNotesUrlOverride = Get-RequiredMetadataValue -Metadata $metadata -Name 'release_url'
    Assert-HttpsUrl -Name 'repository_url' -Value $repositoryUrl
    Assert-HttpsUrl -Name 'license_url' -Value $licenseUrlOverride
    Assert-HttpsUrl -Name 'release_url' -Value $releaseNotesUrlOverride
    $copyrightOverride = [string]$metadata.copyright
    if (-not $PSBoundParameters.ContainsKey('ReleaseNotes') -and $metadata.PSObject.Properties['release_notes']) {
        $ReleaseNotes = [string]$metadata.release_notes
    }
    if ($metadata.PSObject.Properties['tags']) {
        $metadataTags = @($metadata.tags | Where-Object { $_ -match '^[a-z0-9][a-z0-9+._-]{0,39}$' })
    }
    if ($metadata.PSObject.Properties['winget']) {
        $winget = $metadata.winget
        if (-not $PSBoundParameters.ContainsKey('PackageName') -and $winget.PSObject.Properties['package_name']) {
            $PackageName = [string]$winget.package_name
        }
        if (-not $PSBoundParameters.ContainsKey('Moniker') -and $winget.PSObject.Properties['moniker']) {
            $Moniker = [string]$winget.moniker
        }
        if (-not $PSBoundParameters.ContainsKey('GermanShortDescription') -and $winget.PSObject.Properties['short_description_de']) {
            $GermanShortDescription = [string]$winget.short_description_de
        }
        if ($metadataTags.Count -eq 0 -and $winget.PSObject.Properties['tags']) {
            $metadataTags = @($winget.tags | Where-Object { $_ -match '^[a-z0-9][a-z0-9+._-]{0,39}$' })
        }
    }
}

# Pre-release versions are represented via the package version string (e.g. 2.4.0-alpha).
# Winget does not accept an IsPreRelease field in the installer manifest schema.
$repoRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot "..\.."))
$manifestRoot = if ([System.IO.Path]::IsPathRooted($OutputRoot)) {
    [System.IO.Path]::GetFullPath($OutputRoot)
} else {
    [System.IO.Path]::GetFullPath((Join-Path $repoRoot $OutputRoot))
}
$packagePath = $PackageIdentifier -split '\.'
$manifestDir = Join-Path $manifestRoot ((@($PackageIdentifier.Substring(0, 1).ToLowerInvariant()) + $packagePath + @($Version)) -join '\')

New-Item -ItemType Directory -Force -Path $manifestDir | Out-Null

$releaseTag = if ($Version.StartsWith("v")) { $Version } else { "v$Version" }
$licenseUrl = if ($licenseUrlOverride) { $licenseUrlOverride } else { "$repositoryUrl/blob/$releaseTag/LICENSE" }
$releaseNotesUrl = if ($releaseNotesUrlOverride) { $releaseNotesUrlOverride } else { "$repositoryUrl/releases/tag/$releaseTag" }
$author = $Publisher
$copyright = if ($copyrightOverride) { $copyrightOverride } else { "Copyright (c) 2026 ThemisDB Team" }
$defaultTags = @('database', 'multi-model', 'graph', 'vector', 'timeseries', 'nosql', 'acid', 'mvcc', 'aql')
$manifestTags = if ($metadataTags.Count -gt 0) { $metadataTags } else { $defaultTags }
$tagsBlock = ($manifestTags | ForEach-Object { "- $(ConvertTo-YamlScalar -Value $_)" }) -join "`n"

$versionManifestPath = Join-Path $manifestDir "$PackageIdentifier.yaml"
$installerManifestPath = Join-Path $manifestDir "$PackageIdentifier.installer.yaml"
$localeManifestPath = Join-Path $manifestDir "$PackageIdentifier.locale.en-US.yaml"
$germanLocaleManifestPath = Join-Path $manifestDir "$PackageIdentifier.locale.de-DE.yaml"

$versionManifest = @"
PackageIdentifier: $PackageIdentifier
PackageVersion: $Version
DefaultLocale: en-US
ManifestType: version
ManifestVersion: 1.6.0
"@

$installerLines = @(
    "PackageIdentifier: $PackageIdentifier",
    "PackageVersion: $Version",
    "Installers:",
    "- Architecture: x64",
    "  InstallerType: $InstallerType",
    "  InstallerUrl: $InstallerUrl",
    "  InstallerSha256: $($InstallerSha256.ToUpperInvariant())"
)

if ($InstallerType -eq "zip") {
    if ($PackageDependencies.Count -eq 0) {
        $PackageDependencies = @("Microsoft.VCRedist.2015+.x64")
    }

    $portableRelativePath = $PortableRelativeFilePath
    if ($InstallerArchivePath) {
        $actualHash = (Get-FileHash -Algorithm SHA256 -Path $InstallerArchivePath).Hash
        if ($actualHash -ne $InstallerSha256) {
            throw "Installer ZIP checksum does not match InstallerSha256."
        }
        $archive = [System.IO.Compression.ZipFile]::OpenRead((Resolve-Path $InstallerArchivePath).Path)
        try {
            $entries = @($archive.Entries | Where-Object { $_.FullName -match '(^|/)bin/themis_server\.exe$' })
            if ($entries.Count -ne 1) {
                throw "Expected exactly one bin/themis_server.exe in the installer ZIP, found $($entries.Count)."
            }
            $portableRelativePath = $entries[0].FullName.Replace('/', '\')
            if ($portableRelativePath -match '(^|\\)\.\.(\\|$)|^\\|^[A-Za-z]:') {
                throw "Unsafe portable executable path in installer ZIP."
            }
        } finally {
            $archive.Dispose()
        }
    } else {
        $zipRootFolder = Get-ZipRootFolderName -Url $InstallerUrl
        if (-not $portableRelativePath.StartsWith($zipRootFolder, [System.StringComparison]::OrdinalIgnoreCase)) {
            $portableRelativePath = Join-Path $zipRootFolder $portableRelativePath
        }
    }

    $installerLines += @(
        "  NestedInstallerType: portable",
        "  NestedInstallerFiles:",
        "  - RelativeFilePath: $portableRelativePath",
        "    PortableCommandAlias: $PortableCommandAlias"
    )

    if ($PackageDependencies.Count -gt 0) {
        $installerLines += @(
            "  Dependencies:",
            "    PackageDependencies:"
        )

        foreach ($dependency in $PackageDependencies) {
            $installerLines += "    - PackageIdentifier: $dependency"
        }
    }
}

$installerLines += @(
    "ManifestType: installer",
    "ManifestVersion: 1.6.0"
)

$installerManifest = $installerLines -join "`n"

$releaseNotesBlock = ConvertTo-YamlBlock -Value $ReleaseNotes
$germanReleaseNotesText = if ([string]::IsNullOrWhiteSpace($GermanReleaseNotes)) {
        $ReleaseNotes
} else {
        $GermanReleaseNotes
}
$germanReleaseNotesBlock = ConvertTo-YamlBlock -Value $germanReleaseNotesText

$localeManifest = @"
PackageIdentifier: $PackageIdentifier
PackageVersion: $Version
PackageLocale: en-US
Publisher: $(ConvertTo-YamlScalar -Value $Publisher)
PublisherUrl: $(ConvertTo-YamlScalar -Value $PublisherUrl)
PublisherSupportUrl: $(ConvertTo-YamlScalar -Value $PublisherSupportUrl)
Author: $(ConvertTo-YamlScalar -Value $author)
PackageName: $(ConvertTo-YamlScalar -Value $PackageName)
PackageUrl: $(ConvertTo-YamlScalar -Value $PackageUrl)
License: $(ConvertTo-YamlScalar -Value $License)
LicenseUrl: $(ConvertTo-YamlScalar -Value $licenseUrl)
Copyright: $(ConvertTo-YamlScalar -Value $copyright)
ShortDescription: $(ConvertTo-YamlScalar -Value $ShortDescription)
Description: |-
  ThemisDB is a high-performance multi-model database system that supports:
  
  - Relational data with secondary indexes and hybrid query execution
  - Graph traversals across transactional storage
  - Vector search for semantic workloads
  - Time-series analytics and document storage
  - ACID transactions with MVCC and snapshot isolation
  - Operational observability with metrics and tracing
Moniker: $(ConvertTo-YamlScalar -Value $Moniker)
Tags:
$tagsBlock
ReleaseNotes: $releaseNotesBlock
ReleaseNotesUrl: $(ConvertTo-YamlScalar -Value $releaseNotesUrl)
ManifestType: defaultLocale
ManifestVersion: 1.6.0
"@

$germanLocaleManifest = @"
PackageIdentifier: $PackageIdentifier
PackageVersion: $Version
PackageLocale: de-DE
Publisher: $(ConvertTo-YamlScalar -Value $Publisher)
PublisherUrl: $(ConvertTo-YamlScalar -Value $PublisherUrl)
PublisherSupportUrl: $(ConvertTo-YamlScalar -Value $PublisherSupportUrl)
Author: $(ConvertTo-YamlScalar -Value $author)
PackageName: $(ConvertTo-YamlScalar -Value $PackageName)
PackageUrl: $(ConvertTo-YamlScalar -Value $PackageUrl)
License: $(ConvertTo-YamlScalar -Value $License)
LicenseUrl: $(ConvertTo-YamlScalar -Value $licenseUrl)
Copyright: $(ConvertTo-YamlScalar -Value $copyright)
ShortDescription: $(ConvertTo-YamlScalar -Value $GermanShortDescription)
Description: |-
  ThemisDB ist ein hochperformantes Multi-Modell-Datenbanksystem mit:
  
  - Relationalen Daten und hybrider Abfrageausfuehrung
  - Graph-Traversalen auf transaktionalem Speicher
  - Vektorsuche fuer semantische Workloads
  - Zeitreihenanalyse und Dokumentenspeicherung
  - ACID-Transaktionen mit MVCC und Snapshot Isolation
  - Betriebsmetriken und Tracing fuer Observability
ReleaseNotes: $germanReleaseNotesBlock
ReleaseNotesUrl: $(ConvertTo-YamlScalar -Value $releaseNotesUrl)
ManifestType: locale
ManifestVersion: 1.6.0
"@

Set-Content -Path $versionManifestPath -Value $versionManifest -Encoding utf8NoBOM
Set-Content -Path $installerManifestPath -Value $installerManifest -Encoding utf8NoBOM
Set-Content -Path $localeManifestPath -Value $localeManifest -Encoding utf8NoBOM
if ($IncludeGermanLocale) {
    Set-Content -Path $germanLocaleManifestPath -Value $germanLocaleManifest -Encoding utf8NoBOM
}

Write-Host "Generated WinGet manifests:" -ForegroundColor Green
Write-Host "  $versionManifestPath"
Write-Host "  $installerManifestPath"
Write-Host "  $localeManifestPath"
if ($IncludeGermanLocale) {
    Write-Host "  $germanLocaleManifestPath"
}