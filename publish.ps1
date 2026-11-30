<#
.SYNOPSIS
  Twitch Chat Overlay - GitHub publisher (token-safe).

.DESCRIPTION
  Uploads this project to GitHub with version numbers, tags and releases.
  The access token is NEVER stored in this repository: it is read at runtime
  from the GITHUB_TOKEN environment variable, or from the local file
  %USERPROFILE%\.tto-github-token (outside the repo, never uploaded).

  Commands:
    status                        show local-vs-GitHub differences
    release [patch|minor|major|none] ["message"]
                                  upload changes to main, bump version,
                                  tag vX.Y.Z and create a GitHub release
    pr "title" ["message"]        upload changes on a new branch and open
                                  a pull request
    merge <pr-number>             merge an open pull request
    init                          create the GitHub repo if missing
    settoken <token>              store the token locally (hidden)
    autorelease                   used by the scheduler: release only when
                                  something changed
#>
param(
    [Parameter(Position = 0)][string]$Command = "help",
    [Parameter(Position = 1)][string]$Arg1 = "",
    [Parameter(Position = 2)][string]$Arg2 = ""
)

$ErrorActionPreference = "Stop"

$root        = Split-Path -Parent $MyInvocation.MyCommand.Path
$repoName    = "twitch-chat-overlay"
$versionFile = Join-Path $root "VERSION"

# ------------------------------------------------------------------ token --
function Get-Token {
    if ($env:GITHUB_TOKEN -and $env:GITHUB_TOKEN.Trim()) { return $env:GITHUB_TOKEN.Trim() }
    $f = Join-Path $env:USERPROFILE ".tto-github-token"
    if (Test-Path $f) {
        $t = (Get-Content $f -Raw).Trim()
        if ($t) { return $t }
    }
    Write-Host "No GitHub token found. Store one with:" -ForegroundColor Red
    Write-Host "    .\publish.ps1 settoken <your-token>"
    exit 1
}

function Set-Token([string]$t) {
    $f = Join-Path $env:USERPROFILE ".tto-github-token"
    Set-Content -Path $f -Value $t.Trim() -Encoding ASCII
    Write-Host "Token stored in $f" -ForegroundColor Green
    Write-Host "(outside the repository - it can never be uploaded)"
}

# -------------------------------------------------------------------- api --
function GH([string]$method, [string]$path, $body = $null) {
    $h = @{
        Authorization = "Bearer " + (Get-Token)
        "User-Agent"  = "tto-publisher"
        Accept        = "application/vnd.github+json"
    }
    $p = @{
        Method      = $method
        Uri         = ("https://api.github.com" + $path)
        Headers     = $h
        ContentType = "application/json"
    }
    if ($null -ne $body) { $p.Body = ($body | ConvertTo-Json -Depth 25) }
    return Invoke-RestMethod @p
}

# ------------------------------------------------------------- file utils --
$ignoreDirs  = @("tto-chrome-profile", "chrome-profile", ".git", "build", "node_modules", ".vs")
$ignoreFiles = @("window-size.txt", ".github-token", ".env", ".DS_Store", "Thumbs.db")
$ignoreExt   = @(".log", ".token", ".tmp", ".bak", ".suo", ".user", ".swp")

function Test-Ignored([string]$rel) {
    $parts = $rel -split "/"
    foreach ($d in $ignoreDirs) { if ($parts -contains $d) { return $true } }
    $leaf = $parts[$parts.Length - 1]
    if ($ignoreFiles -contains $leaf) { return $true }
    foreach ($e in $ignoreExt) { if ($leaf.ToLower().EndsWith($e)) { return $true } }
    return $false
}

function Get-BlobSha([byte[]]$bytes) {
    $header = [Text.Encoding]::ASCII.GetBytes("blob $($bytes.Length)`0")
    $all = New-Object byte[] ($header.Length + $bytes.Length)
    [Array]::Copy($header, 0, $all, 0, $header.Length)
    [Array]::Copy($bytes, 0, $all, $header.Length, $bytes.Length)
    $sha1 = [Security.Cryptography.SHA1]::Create()
    return (($sha1.ComputeHash($all) | ForEach-Object { $_.ToString("x2") }) -join "")
}

function Get-LocalFiles {
    $out = @()
    Get-ChildItem -Path $root -Recurse -File | ForEach-Object {
        $rel = $_.FullName.Substring($root.Length).TrimStart("\", "/") -replace "\\", "/"
        if (-not (Test-Ignored $rel)) {
            $bytes = [IO.File]::ReadAllBytes($_.FullName)
            $out += [pscustomobject]@{ Path = $rel; Sha = (Get-BlobSha $bytes); Bytes = $bytes }
        }
    }
    return $out
}

# ------------------------------------------------------------------ state --
function Get-Version {
    if (Test-Path $versionFile) {
        $v = (Get-Content $versionFile -Raw).Trim()
        if ($v) { return $v }
    }
    return "1.0.0"
}

function Step-Version([string]$v, [string]$bump) {
    $parts = $v.Split(".")
    $maj = [int]$parts[0]; $min = [int]$parts[1]; $pat = [int]$parts[2]
    switch ($bump) {
        "major" { $maj++; $min = 0; $pat = 0 }
        "minor" { $min++; $pat = 0 }
        default { $pat++ }
    }
    return "$maj.$min.$pat"
}

function Get-Head($full, $branch) {
    try {
        $ref = GH GET "/repos/$full/git/ref/heads/$branch"
        $sha = $ref.object.sha
        $commit = GH GET "/repos/$full/git/commits/$sha"
        return @{ Sha = $sha; TreeSha = $commit.tree.sha }
    } catch { return $null }
}

function Get-RemoteMap($full, $head) {
    $map = @{}
    if ($null -eq $head) { return $map }
    $tree = GH GET ("/repos/$full/git/trees/" + $head.TreeSha + "?recursive=1")
    foreach ($t in $tree.tree) {
        if ($t.type -eq "blob") { $map[$t.path] = $t.sha }
    }
    return $map
}

function Get-Changes($local, $remoteMap) {
    $changed = @()
    foreach ($f in $local) {
        if (-not $remoteMap.ContainsKey($f.Path) -or $remoteMap[$f.Path] -ne $f.Sha) {
            $changed += $f
        }
    }
    $deleted = @()
    foreach ($p in $remoteMap.Keys) {
        $found = $false
        foreach ($f in $local) { if ($f.Path -eq $p) { $found = $true; break } }
        if (-not $found) { $deleted += $p }
    }
    return @{ Changed = $changed; Deleted = $deleted }
}

function New-Notes($message, $changes) {
    $lines = @()
    if ($message) { $lines += $message; $lines += "" }
    if ($changes.Changed.Count -gt 0) {
        $lines += "Files uploaded:"
        foreach ($f in $changes.Changed) { $lines += ("- " + $f.Path) }
    }
    if ($changes.Deleted.Count -gt 0) {
        $lines += ""
        $lines += "Files removed:"
        foreach ($p in $changes.Deleted) { $lines += ("- " + $p) }
    }
    return ($lines -join "`n")
}

# ------------------------------------------------------------- publishing --
function Publish-Commit($full, $branch, $message, $changes, $parent, $ver) {
    $entries = @()
    foreach ($f in $changes.Changed) {
        $blob = GH POST "/repos/$full/git/blobs" @{
            content  = [Convert]::ToBase64String($f.Bytes)
            encoding = "base64"
        }
        $entries += @{ path = $f.Path; mode = "100644"; type = "blob"; sha = $blob.sha }
    }
    foreach ($p in $changes.Deleted) {
        $entries += @{ path = $p; mode = "100644"; type = "blob"; sha = $null }
    }

    $treeBody = @{ tree = $entries }
    if ($null -ne $parent) { $treeBody.base_tree = $parent.TreeSha }
    $tree = GH POST "/repos/$full/git/trees" $treeBody

    $commitBody = @{
        message = $message
        tree    = $tree.sha
        author  = @{
            name  = "tto-publisher"
            email = $script:noreply
            date  = (Get-Date).ToUniversalTime().ToString("yyyy-MM-ddTHH:mm:ssZ")
        }
        parents = @()
    }
    if ($null -ne $parent) { $commitBody.parents = @($parent.Sha) }
    $commit = GH POST "/repos/$full/git/commits" $commitBody

    try {
        $null = GH GET "/repos/$full/git/ref/heads/$branch"
        $null = GH PATCH ("/repos/$full/git/refs/heads/" + $branch) @{ sha = $commit.sha; force = $false }
    } catch {
        $null = GH POST "/repos/$full/git/refs" @{
            ref = ("refs/heads/" + $branch)
            sha = $commit.sha
        }
    }
    return $commit
}

function Show-Changes($changes) {
    foreach ($f in $changes.Changed) { Write-Host ("  + " + $f.Path) }
    foreach ($p in $changes.Deleted) { Write-Host ("  - " + $p) }
}

function Initialize-Repo($full, $changes, $ver) {
    # GitHub refuses blob/tree calls on an empty repo, so create the very
    # first commit through the Contents API (works on empty repositories).
    if ($changes.Changed.Count -eq 0) { return }
    $f = $changes.Changed[0]
    $body = @{
        message = ("v" + $ver + " - initial commit")
        content = [Convert]::ToBase64String($f.Bytes)
        branch  = "main"
    }
    try {
        $null = GH PUT ("/repos/$full/contents/" + $f.Path) $body
    } catch {
        $body.Remove("branch")
        $null = GH PUT ("/repos/$full/contents/" + $f.Path) $body
    }
}

# ------------------------------------------------------------------ setup --
# (skip the API login for local-only commands like settoken/help)
$needsApi = -not ($Command.ToLower() -in @("settoken", "help"))
if ($needsApi) {
    $user = GH GET "/user"
    $full = "$($user.login)/$repoName"
    $script:noreply = "$($user.id)+$($user.login)@users.noreply.github.com"
    $repoUrl = "https://github.com/$full"
}

# ----------------------------------------------------------------- switch --
switch ($Command.ToLower()) {

    "settoken" {
        if (-not $Arg1) { Write-Host "usage: publish.bat settoken <token>" -ForegroundColor Red; exit 1 }
        Set-Token $Arg1
        $me = GH GET "/user"
        Write-Host ("Token valid - authenticated as " + $me.login) -ForegroundColor Green
    }

    "init" {
        try {
            $repo = GH GET "/repos/$full"
            Write-Host "Repo already exists: $repoUrl"
        } catch {
            $repo = GH POST "/user/repos" @{
                name        = $repoName
                private     = $false
                description = "Local Twitch chat overlay for OBS - browser source, Chrome launcher and OBS plugin. No API keys needed."
            }
            Write-Host "Public repo created: $repoUrl" -ForegroundColor Green
        }
    }

    "status" {
        $head = Get-Head $full "main"
        $local = Get-LocalFiles
        $changes = Get-Changes $local (Get-RemoteMap $full $head)
        Write-Host ("repo    : " + $repoUrl)
        Write-Host ("version : " + (Get-Version))
        Write-Host ("changes : " + $changes.Changed.Count + " new/changed, " + $changes.Deleted.Count + " removed")
        Show-Changes $changes
        if ($changes.Changed.Count -eq 0 -and $changes.Deleted.Count -eq 0) {
            Write-Host "Everything is already on GitHub." -ForegroundColor Green
        } else {
            Write-Host 'Upload with:  publish.bat release "your message"'
        }
    }

    "release" {
        $bump = "patch"; $message = $Arg1
        if ($Arg1 -in @("patch", "minor", "major", "none")) { $bump = $Arg1; $message = $Arg2 }

        $ver = Get-Version
        if ($bump -ne "none") {
            $ver = Step-Version $ver $bump
            Set-Content -Path $versionFile -Value $ver -Encoding ASCII
        }

        $head = Get-Head $full "main"
        $changes = Get-Changes (Get-LocalFiles) (Get-RemoteMap $full $head)
        if ($changes.Changed.Count -eq 0 -and $changes.Deleted.Count -eq 0) {
            # nothing to upload - but if this version has no release yet
            # (e.g. right after merging a pull request), tag and release it
            $exists = $true
            try { $null = GH GET ("/repos/$full/releases/tags/v" + $ver) } catch { $exists = $false }
            if ($exists) {
                Write-Host "Nothing changed - nothing to upload."
            } else {
                if (-not $message) { $message = "v$ver" }
                $rel = GH POST "/repos/$full/releases" @{
                    tag_name         = "v$ver"
                    target_commitish = $head.Sha
                    name             = "v$ver"
                    body             = ("v$ver - " + $message)
                    draft            = $false
                    prerelease       = $false
                }
                Write-Host ("Released v" + $ver + " (tagged current main)") -ForegroundColor Green
                Write-Host ("Release page: " + $rel.html_url)
            }
            exit 0
        }

        if (-not $message) { $message = "v$ver" }
        $notes = New-Notes ("v$ver - " + $message) $changes
        if ($null -eq $head) {
            Initialize-Repo $full $changes $ver
            $head = Get-Head $full "main"
        }
        $commit = Publish-Commit $full "main" ("v$ver - " + $message) $changes $head $ver
        $rel = GH POST "/repos/$full/releases" @{
            tag_name         = "v$ver"
            target_commitish = $commit.sha
            name             = "v$ver"
            body             = $notes
            draft            = $false
            prerelease       = $false
        }
        Write-Host ("Released v" + $ver) -ForegroundColor Green
        Show-Changes $changes
        Write-Host ("Release page: " + $rel.html_url)
    }

    "pr" {
        if (-not $Arg1) { Write-Host 'usage: publish.bat pr "title" ["message"]' -ForegroundColor Red; exit 1 }
        $title = $Arg1; $message = $Arg2

        $ver = Step-Version (Get-Version) "patch"
        Set-Content -Path $versionFile -Value $ver -Encoding ASCII

        $head = Get-Head $full "main"
        $changes = Get-Changes (Get-LocalFiles) (Get-RemoteMap $full $head)
        if ($changes.Changed.Count -eq 0 -and $changes.Deleted.Count -eq 0) {
            Write-Host "Nothing changed - nothing to propose."
            exit 0
        }

        $branch = "change/v$ver"
        if ($null -ne (Get-Head $full $branch)) {
            $branch = $branch + "-" + (Get-Date -Format "yyyyMMdd-HHmmss")
        }
        $notes = New-Notes $message $changes
        if ($null -eq $head) {
            Initialize-Repo $full $changes $ver
            $head = Get-Head $full "main"
        }
        $null = Publish-Commit $full $branch ("v$ver - " + $title) $changes $head $ver
        $pr = GH POST "/repos/$full/pulls" @{
            title = $title
            head  = $branch
            base  = "main"
            body  = $notes
        }
        Write-Host ("Pull request opened: " + $pr.html_url) -ForegroundColor Green
        Write-Host ("Merge it with:  publish.bat merge " + $pr.number)
    }

    "merge" {
        if (-not $Arg1) { Write-Host "usage: publish.bat merge <pr-number>" -ForegroundColor Red; exit 1 }
        $r = GH PUT ("/repos/$full/pulls/" + $Arg1 + "/merge") @{ merge_method = "squash" }
        if ($r.merged) {
            Write-Host ("PR #" + $Arg1 + " merged.") -ForegroundColor Green
        } else {
            Write-Host ("Merge failed: " + $r.message) -ForegroundColor Red
        }
    }

    "autorelease" {
        $head = Get-Head $full "main"
        $changes = Get-Changes (Get-LocalFiles) (Get-RemoteMap $full $head)
        if ($changes.Changed.Count -eq 0 -and $changes.Deleted.Count -eq 0) { exit 0 }
        $n = $changes.Changed.Count + $changes.Deleted.Count
        Write-Host ("auto-release: " + $n + " file(s) changed")
        & $MyInvocation.MyCommand.Path release patch ("auto-sync: " + $n + " file(s) changed")
    }

    default {
        Write-Host "Twitch Chat Overlay - GitHub publisher"
        Write-Host ""
        Write-Host "  publish.bat status                     show what would upload"
        Write-Host "  publish.bat release `"message`"          upload + patch version + tag + release"
        Write-Host "  publish.bat release minor `"message`"    upload + minor/major version bump"
        Write-Host "  publish.bat pr `"title`" `"message`"      propose changes as a pull request"
        Write-Host "  publish.bat merge <pr-number>          merge a pull request"
        Write-Host "  publish.bat init                       create the GitHub repo"
        Write-Host "  publish.bat settoken <token>           store the GitHub token locally"
        Write-Host "  publish.bat autorelease                release only when changed (scheduler)"
    }
}
