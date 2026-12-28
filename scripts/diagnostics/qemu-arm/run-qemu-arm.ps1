<#
.SYNOPSIS
Download QEMU (Windows ARM) + an ARMv7 generic Linux kernel and boot it with
its serial console wired to COM4, ready for `ptx --serial COM3`.

.DESCRIPTION
Cache layout (default: %LOCALAPPDATA%\ptx\qemu-arm):
  qemu-w64-setup.exe        QEMU Windows installer (downloaded once)
  qemu\qemu-system-arm.exe  extracted QEMU (with 7-Zip)
  alpine\vmlinuz-lts        Alpine ARMv7 generic (multi-platform) kernel
  alpine\initramfs-lts      matching initramfs
  alpine\initramfs-lts-ptx  initramfs + overlay /init that runs
                            `busybox --install -s`, mounts /proc /sys /dev
                            and then execs /bin/sh

The guest boots with its ARMv7 serial console (ttyAMA0) dropping straight to
a busybox shell; the boot log and shell appear on COM3 in ptx.  The overlay
init installs the busybox applet symlinks and mounts procfs, so
`cat /proc/version`, `uname -m` and the other standard busybox commands work.

Serial wiring (existing null-modem pair COM3 <-> COM4; either end works):
  QEMU's Windows host-serial chardev asks for a DCB via CommConfigDialogA().
  The dialog/GetDefaultCommConfigA() path supplies XonChar == XoffChar == 0,
  which virtualserial2um rejects in IOCTL_SERIAL_SET_CHARS, so direct
  `-chardev serial,path=COM4` fails with "Failed SetCommState".
  By default this script therefore opens COM4 with .NET SerialPort (a valid
  DCB) and bridges it to a loopback TCP chardev that QEMU's serial port uses.
  Use -DirectCom to let QEMU open COM4 directly instead (click OK in the COM4
  Properties dialog; needs a driver that accepts the dialog's DCB).

.EXAMPLE
  powershell -ExecutionPolicy Bypass -File scripts\diagnostics\qemu-arm\run-qemu-arm.ps1
  # then in another terminal:
  ms-windows\build-portable\bin\ptx.exe --serial COM3

.EXAMPLE
  # non-interactive smoke test: run QEMU for 15 seconds and exit
  powershell -ExecutionPolicy Bypass -File scripts\diagnostics\qemu-arm\run-qemu-arm.ps1 -Seconds 15
#>
param(
    [string]$CacheDir = '',
    [string]$ComPort = 'COM4',
    [string]$PtxPort = 'COM3',
    [int]$Baud = 115200,
    [int]$RamMb = 512,
    [int]$Seconds = 0,
    [switch]$ForceDownload,
    [switch]$NoDownload,
    [switch]$DirectCom,
    [string]$QemuUrl = 'https://qemu.weilnetz.de/w64/qemu-w64-setup-20261218.exe',
    [string]$KernelUrl = 'https://dl-cdn.alpinelinux.org/alpine/latest-stable/releases/armv7/netboot/vmlinuz-lts',
    [string]$InitrdUrl = 'https://dl-cdn.alpinelinux.org/alpine/latest-stable/releases/armv7/netboot/initramfs-lts'
)

$ErrorActionPreference = 'Stop'

if ($CacheDir -eq '') {
    $CacheDir = Join-Path $env:LOCALAPPDATA 'ptx\qemu-arm'
}
New-Item -ItemType Directory -Force -Path $CacheDir | Out-Null

$qemuDir = Join-Path $CacheDir 'qemu'
$qemuExe = Join-Path $qemuDir 'qemu-system-arm.exe'
$installer = Join-Path $CacheDir 'qemu-w64-setup.exe'
$alpineDir = Join-Path $CacheDir 'alpine'
$kernel = Join-Path $alpineDir 'vmlinuz-lts'
$initrd = Join-Path $alpineDir 'initramfs-lts'
$initrdPtx = Join-Path $alpineDir 'initramfs-lts-ptx'
New-Item -ItemType Directory -Force -Path $alpineDir | Out-Null

function Find-7Zip {
    foreach ($p in @('C:\Program Files\7-Zip\7z.exe',
                     'C:\Program Files (x86)\7-Zip\7z.exe')) {
        if (Test-Path $p) { return $p }
    }
    $cmd = Get-Command 7z.exe -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }
    throw '7-Zip (7z.exe) is required to extract the QEMU installer. Install 7-Zip or pass -NoDownload with an existing QEMU tree.'
}

function Download-File([string]$Url, [string]$Dest) {
    if ((Test-Path $Dest) -and -not $ForceDownload) {
        Write-Host "Using cached $(Split-Path -Leaf $Dest): $Dest"
        return
    }
    $tmp = "$Dest.part"
    Remove-Item -Force -ErrorAction SilentlyContinue $tmp
    Write-Host "Downloading $Url"
    $curl = Get-Command curl.exe -ErrorAction SilentlyContinue
    if ($curl) {
        & $curl.Source -L --fail --retry 3 -o $tmp $Url
        if ($LASTEXITCODE -ne 0) {
            Remove-Item -Force -ErrorAction SilentlyContinue $tmp
            throw "curl failed ($LASTEXITCODE) downloading $Url"
        }
    } else {
        Invoke-WebRequest -Uri $Url -OutFile $tmp -UseBasicParsing
    }
    Move-Item -Force $tmp $Dest
}

function Quote-Arg([string]$Value) {
    return '"' + ($Value -replace '"', '\"') + '"'
}

# Append an overlay cpio archive with a custom /init to the Alpine initramfs.
# The minimal initramfs has /bin/busybox but no applet symlinks; the overlay
# /init runs `busybox --install -s` before starting the shell so `cat`, `uname`
# and friends are on PATH.
function Write-CpioEntry($stream, [string]$name, [byte[]]$data, [uint32]$mode) {
    $ascii = [System.Text.Encoding]::ASCII
    $nameBytes = $ascii.GetBytes($name)
    $header = '070701' +
        ('{0:x8}' -f 1) + ('{0:x8}' -f $mode) + ('{0:x8}' -f 0) +
        ('{0:x8}' -f 0) + ('{0:x8}' -f 1) + ('{0:x8}' -f 0) +
        ('{0:x8}' -f $data.Length) + ('{0:x8}' -f 0) + ('{0:x8}' -f 0) +
        ('{0:x8}' -f 0) + ('{0:x8}' -f 0) +
        ('{0:x8}' -f ($nameBytes.Length + 1)) + ('{0:x8}' -f 0)
    $hb = $ascii.GetBytes($header)
    $stream.Write($hb, 0, $hb.Length)
    $stream.Write($nameBytes, 0, $nameBytes.Length)
    $stream.WriteByte(0)
    while (($stream.Position % 4) -ne 0) { $stream.WriteByte(0) }
    if ($data.Length -gt 0) { $stream.Write($data, 0, $data.Length) }
    while (($stream.Position % 4) -ne 0) { $stream.WriteByte(0) }
}

function Build-PtxInitramfs([string]$Source, [string]$Dest) {
    if ((Test-Path $Dest) -and -not $ForceDownload -and
        ((Get-Item $Dest).LastWriteTime -ge (Get-Item $Source).LastWriteTime)) {
        Write-Host "Using cached initramfs overlay: $Dest"
        return
    }
    $scriptText = "#!/bin/sh`n/bin/busybox --install -s`nmount -t proc proc /proc`nmount -t sysfs sysfs /sys`nmount -t devtmpfs devtmpfs /dev 2>/dev/null`nexec /bin/sh`n"
    $data = [System.Text.Encoding]::ASCII.GetBytes($scriptText)
    $overlayStream = New-Object System.IO.MemoryStream
    Write-CpioEntry $overlayStream 'init' $data 0x81ED
    Write-CpioEntry $overlayStream 'TRAILER!!!' ([byte[]]@()) 0
    $overlay = $overlayStream.ToArray()

    $inBytes = [System.IO.File]::ReadAllBytes($Source)
    $inStream = New-Object System.IO.MemoryStream(,$inBytes)
    $gzIn = New-Object System.IO.Compression.GZipStream(
        $inStream, [System.IO.Compression.CompressionMode]::Decompress)
    $rawStream = New-Object System.IO.MemoryStream
    $gzIn.CopyTo($rawStream)
    $gzIn.Dispose()
    $raw = $rawStream.ToArray()

    $combined = New-Object byte[] ($raw.Length + $overlay.Length)
    [Array]::Copy($raw, 0, $combined, 0, $raw.Length)
    [Array]::Copy($overlay, 0, $combined, $raw.Length, $overlay.Length)

    $outStream = New-Object System.IO.MemoryStream
    $gzOut = New-Object System.IO.Compression.GZipStream(
        $outStream, [System.IO.Compression.CompressionMode]::Compress)
    $gzOut.Write($combined, 0, $combined.Length)
    $gzOut.Dispose()
    [System.IO.File]::WriteAllBytes($Dest, $outStream.ToArray())
    Write-Host "Built initramfs overlay: $Dest"
}

if (-not $NoDownload) {
    if (-not (Test-Path $qemuExe)) {
        Download-File $QemuUrl $installer
        $seven = Find-7Zip
        Write-Host "Extracting QEMU to $qemuDir ..."
        if (Test-Path $qemuDir) { Remove-Item -Recurse -Force $qemuDir }
        New-Item -ItemType Directory -Force -Path $qemuDir | Out-Null
        & $seven x -y "-o$qemuDir" $installer | Out-Null
        if ($LASTEXITCODE -ne 0 -or -not (Test-Path $qemuExe)) {
            throw "Failed to extract QEMU from $installer"
        }
    } else {
        Write-Host "Using cached QEMU: $qemuExe"
    }
    Download-File $KernelUrl $kernel
    Download-File $InitrdUrl $initrd
} else {
    foreach ($f in @($qemuExe, $kernel, $initrd)) {
        if (-not (Test-Path $f)) {
            throw "Missing $f (run without -NoDownload or populate $CacheDir)"
        }
    }
}
Build-PtxInitramfs $initrd $initrdPtx

$qemuOut = Join-Path $CacheDir 'qemu-stdout.log'
$qemuErr = Join-Path $CacheDir 'qemu-stderr.log'
Remove-Item -Force -ErrorAction SilentlyContinue $qemuOut, $qemuErr

$commonArgs = @(
    '-M', 'virt',
    '-cpu', 'cortex-a15',
    '-m', "$RamMb",
    '-kernel', $kernel,
    '-initrd', $initrdPtx,
    '-append', 'console=ttyAMA0',
    '-display', 'none',
    '-monitor', 'none'
)

$serial = $null
$listener = $null
$client = $null
$stream = $null
$qemu = $null

try {
    if (-not $DirectCom) {
        $serial = New-Object System.IO.Ports.SerialPort(
            $ComPort, $Baud,
            [System.IO.Ports.Parity]::None,
            8,
            [System.IO.Ports.StopBits]::One)
        $serial.Handshake = [System.IO.Ports.Handshake]::None
        $serial.ReadTimeout = 0
        $serial.WriteTimeout = 2000
        $serial.DtrEnable = $true
        $serial.RtsEnable = $true
        $serial.Open()

        $listener = New-Object System.Net.Sockets.TcpListener(
            [System.Net.IPAddress]::Loopback, 0)
        $listener.Start()
        $tcpPort = $listener.LocalEndpoint.Port
        $extraArgs = @(
            '-chardev', "socket,id=ser0,host=127.0.0.1,port=$tcpPort",
            '-serial', 'chardev:ser0'
        )
        Write-Host "Serial bridge: $ComPort ($Baud 8N1) <-> tcp://127.0.0.1:$tcpPort"
    } else {
        $extraArgs = @(
            '-chardev', "serial,path=$ComPort,id=ser0",
            '-serial', 'chardev:ser0'
        )
        Write-Host "QEMU serial: direct $ComPort (click OK in the COM Properties dialog)"
    }

    $argString = (($commonArgs + $extraArgs) |
        ForEach-Object { Quote-Arg $_ }) -join ' '
    $qemu = Start-Process -FilePath $qemuExe -ArgumentList $argString `
        -PassThru -WindowStyle Hidden `
        -RedirectStandardOutput $qemuOut -RedirectStandardError $qemuErr

    Write-Host "QEMU PID $($qemu.Id); ARMv7 kernel: $kernel"
    Write-Host "Guest shell is on ttyAMA0; $ComPort is the QEMU side, $PtxPort is the ptx side."

    if (-not $DirectCom) {
        $deadline = (Get-Date).AddSeconds(10)
        while (-not $listener.Pending()) {
            if ($qemu.HasExited) {
                $errText = if (Test-Path $qemuErr) { Get-Content $qemuErr -Raw } else { '' }
                throw "QEMU exited before connecting (exit $($qemu.ExitCode)). $errText"
            }
            if ((Get-Date) -gt $deadline) {
                throw 'Timed out waiting for QEMU to connect to the serial bridge.'
            }
            Start-Sleep -Milliseconds 20
        }
        $client = $listener.AcceptTcpClient()
        $client.NoDelay = $true
        $stream = $client.GetStream()
    }

    Write-Host "Run ptx: ms-windows\build-portable\bin\ptx.exe --serial $PtxPort"
    Write-Host 'Try: cat /proc/version'
    Write-Host 'Press Ctrl+C to stop QEMU.'

    $buf = New-Object byte[] 4096
    $start = Get-Date
    while (-not $qemu.HasExited) {
        if ($Seconds -gt 0 -and ((Get-Date) - $start).TotalSeconds -ge $Seconds) {
            break
        }
        if ($DirectCom) {
            Start-Sleep -Milliseconds 100
            continue
        }
        $moved = $false
        try {
            $avail = $serial.BytesToRead
            if ($avail -gt 0) {
                $want = [Math]::Min($buf.Length, $avail)
                $n = $serial.Read($buf, 0, $want)
                if ($n -gt 0) {
                    $stream.Write($buf, 0, $n)
                    $stream.Flush()
                    $moved = $true
                }
            }
            if ($stream.DataAvailable) {
                $n = $stream.Read($buf, 0, $buf.Length)
                if ($n -gt 0) {
                    $serial.Write($buf, 0, $n)
                    $moved = $true
                } elseif ($n -eq 0) {
                    break
                }
            }
        } catch [System.TimeoutException] {
        } catch [System.IO.IOException] {
            break
        } catch [System.InvalidOperationException] {
            break
        }
        if (-not $moved) { Start-Sleep -Milliseconds 1 }
    }
} finally {
    if ($qemu -and -not $qemu.HasExited) {
        try { Stop-Process -Id $qemu.Id -Force -ErrorAction SilentlyContinue } catch {}
        try { $qemu.WaitForExit(2000) | Out-Null } catch {}
    }
    if ($stream) { try { $stream.Dispose() } catch {} }
    if ($client) { try { $client.Close() } catch {} }
    if ($listener) { try { $listener.Stop() } catch {} }
    if ($serial) {
        try { if ($serial.IsOpen) { $serial.Close() } } catch {}
        try { $serial.Dispose() } catch {}
    }
}

if ($qemu -and $qemu.HasExited -and $qemu.ExitCode -ne 0) {
    if (Test-Path $qemuErr) { Get-Content $qemuErr | Write-Host }
    exit $qemu.ExitCode
}
