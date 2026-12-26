using System;
using System.Diagnostics;
using System.IO;
using System.Net.NetworkInformation;
using System.Runtime.InteropServices;
using System.Text;

namespace MetroSlashNative {
  public struct TelemetrySnapshot {
    public string PcName;
    public int CpuPct;
    public int RamPct;
    public int RamUsedGb10;
    public int RamTotalGb10;
    public int DiskPct;
    public int NetDownKBs;
    public int NetUpKBs;
    public int UptimeMin;
    public string ActiveApp;
  }

  public static class NativeHost {
    [StructLayout(LayoutKind.Sequential)]
    private struct FILETIME { public uint Low; public uint High; }

    [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Auto)]
    private struct MEMORYSTATUSEX {
      public uint dwLength;
      public uint dwMemoryLoad;
      public ulong ullTotalPhys;
      public ulong ullAvailPhys;
      public ulong ullTotalPageFile;
      public ulong ullAvailPageFile;
      public ulong ullTotalVirtual;
      public ulong ullAvailVirtual;
      public ulong ullAvailExtendedVirtual;
    }

    [DllImport("kernel32.dll", SetLastError = true)]
    private static extern bool GetSystemTimes(out FILETIME idle, out FILETIME kernel, out FILETIME user);

    [DllImport("kernel32.dll", CharSet = CharSet.Auto, SetLastError = true)]
    private static extern bool GlobalMemoryStatusEx(ref MEMORYSTATUSEX lpBuffer);

    [DllImport("kernel32.dll")]
    private static extern ulong GetTickCount64();

    [DllImport("user32.dll")]
    private static extern void keybd_event(byte bVk, byte bScan, uint dwFlags, UIntPtr dwExtraInfo);

    [DllImport("user32.dll")]
    private static extern bool LockWorkStation();

    [DllImport("user32.dll")]
    private static extern IntPtr GetForegroundWindow();

    [DllImport("user32.dll", CharSet = CharSet.Unicode)]
    private static extern int GetWindowTextW(IntPtr hWnd, StringBuilder text, int maxLen);

    [DllImport("user32.dll")]
    private static extern IntPtr SendMessageW(IntPtr hWnd, uint msg, IntPtr wParam, IntPtr lParam);

    private static ulong _prevIdle, _prevKernel, _prevUser;
    private static bool _hasPrevCpu = false;
    private static long _prevRxBytes = 0, _prevTxBytes = 0;
    private static DateTime _prevNetTime = DateTime.MinValue;

    private static ulong ToU64(FILETIME ft) {
      return ((ulong)ft.High << 32) | ft.Low;
    }

    public static int SampleCpuPercent() {
      FILETIME idle, kernel, user;
      if (!GetSystemTimes(out idle, out kernel, out user)) return 0;
      ulong i = ToU64(idle), k = ToU64(kernel), u = ToU64(user);
      if (!_hasPrevCpu) {
        _prevIdle = i; _prevKernel = k; _prevUser = u;
        _hasPrevCpu = true;
        return 0;
      }
      ulong di = i - _prevIdle, dk = k - _prevKernel, du = u - _prevUser;
      _prevIdle = i; _prevKernel = k; _prevUser = u;
      ulong total = dk + du;
      if (total == 0) return 0;
      long busy = (long)(total - di);
      if (busy < 0) busy = 0;
      return (int)Math.Min(100, Math.Max(0, (busy * 100L) / (long)total));
    }

    public static void SampleNetSpeed(out int downKBs, out int upKBs) {
      downKBs = 0; upKBs = 0;
      long rx = 0, tx = 0;
      try {
        foreach (var ni in NetworkInterface.GetAllNetworkInterfaces()) {
          if (ni.OperationalStatus != OperationalStatus.Up) continue;
          if (ni.NetworkInterfaceType == NetworkInterfaceType.Loopback ||
              ni.NetworkInterfaceType == NetworkInterfaceType.Tunnel) continue;
          var st = ni.GetIPv4Statistics();
          rx += st.BytesReceived;
          tx += st.BytesSent;
        }
      } catch { }
      DateTime now = DateTime.UtcNow;
      if (_prevNetTime != DateTime.MinValue) {
        double dt = (now - _prevNetTime).TotalSeconds;
        if (dt > 0.15) {
          long drx = Math.Max(0, rx - _prevRxBytes);
          long dtx = Math.Max(0, tx - _prevTxBytes);
          downKBs = (int)Math.Min(999999, (drx / 1024.0) / dt);
          upKBs   = (int)Math.Min(999999, (dtx / 1024.0) / dt);
        }
      }
      _prevRxBytes = rx;
      _prevTxBytes = tx;
      _prevNetTime = now;
    }

    public static string GetActiveWindowTitle() {
      try {
        IntPtr h = GetForegroundWindow();
        if (h == IntPtr.Zero) return "Escritorio";
        var sb = new StringBuilder(64);
        int n = GetWindowTextW(h, sb, sb.Capacity);
        if (n <= 0) return "Escritorio";
        string s = sb.ToString().Trim();
        // Keep the trailing app name after " - " when very long
        int dash = s.LastIndexOf(" - ");
        if (s.Length > 26 && dash > 0 && (s.Length - dash - 3) >= 3) {
          s = s.Substring(dash + 3);
        }
        if (s.Length > 30) s = s.Substring(0, 30);
        return s;
      } catch { return "Windows"; }
    }

    public static TelemetrySnapshot CollectTelemetry() {
      var snap = new TelemetrySnapshot();
      snap.PcName = Environment.MachineName;
      snap.CpuPct = SampleCpuPercent();

      var mem = new MEMORYSTATUSEX();
      mem.dwLength = (uint)Marshal.SizeOf(typeof(MEMORYSTATUSEX));
      if (GlobalMemoryStatusEx(ref mem)) {
        snap.RamPct = (int)mem.dwMemoryLoad;
        double totGb = mem.ullTotalPhys / (1024.0 * 1024.0 * 1024.0);
        double usedGb = (mem.ullTotalPhys - mem.ullAvailPhys) / (1024.0 * 1024.0 * 1024.0);
        snap.RamTotalGb10 = (int)Math.Round(totGb * 10.0);
        snap.RamUsedGb10  = (int)Math.Round(usedGb * 10.0);
      }

      try {
        var di = new DriveInfo("C");
        if (di.IsReady && di.TotalSize > 0) {
          snap.DiskPct = (int)Math.Round(((di.TotalSize - di.AvailableFreeSpace) * 100.0) / di.TotalSize);
        }
      } catch { }

      int dn, up;
      SampleNetSpeed(out dn, out up);
      snap.NetDownKBs = dn;
      snap.NetUpKBs   = up;
      snap.UptimeMin  = (int)(GetTickCount64() / 60000UL);
      snap.ActiveApp  = GetActiveWindowTitle();
      return snap;
    }

    private const uint KEYUP = 0x0002;
    private static void Tap(byte vk) {
      keybd_event(vk, 0, 0, UIntPtr.Zero);
      keybd_event(vk, 0, KEYUP, UIntPtr.Zero);
    }
    private static void Combo(byte mod, byte vk) {
      keybd_event(mod, 0, 0, UIntPtr.Zero);
      keybd_event(vk, 0, 0, UIntPtr.Zero);
      keybd_event(vk, 0, KEYUP, UIntPtr.Zero);
      keybd_event(mod, 0, KEYUP, UIntPtr.Zero);
    }
    private static void Combo3(byte m1, byte m2, byte vk) {
      keybd_event(m1, 0, 0, UIntPtr.Zero);
      keybd_event(m2, 0, 0, UIntPtr.Zero);
      keybd_event(vk, 0, 0, UIntPtr.Zero);
      keybd_event(vk, 0, KEYUP, UIntPtr.Zero);
      keybd_event(m2, 0, KEYUP, UIntPtr.Zero);
      keybd_event(m1, 0, KEYUP, UIntPtr.Zero);
    }

    public static bool ExecuteMacro(string cmd) {
      if (string.IsNullOrWhiteSpace(cmd)) return false;
      try {
        switch (cmd.Trim().ToUpperInvariant()) {
          // Page 1: Media & Audio
          case "MEDIA_PLAY":   Tap(0xB3); return true;
          case "MEDIA_NEXT":   Tap(0xB0); return true;
          case "MEDIA_PREV":   Tap(0xB1); return true;
          case "MEDIA_STOP":   Tap(0xB2); return true;
          case "VOL_UP":       Tap(0xAF); return true;
          case "VOL_DOWN":     Tap(0xAE); return true;
          case "VOL_MUTE":     Tap(0xAD); return true;
          case "SCREENSHOT":   Tap(0x2C); return true;
          case "SNIP_TOOL":    Combo3(0x5B, 0x10, 0x53); return true; // Win+Shift+S
          case "OPEN_TERM":
            try { Process.Start("wt.exe"); } catch { Process.Start("powershell.exe"); }
            return true;
          case "OPEN_EXPL":    Combo(0x5B, 0x45); return true; // Win+E
          case "LOCK_PC":      LockWorkStation(); return true;

          // Page 2: System & Dev Productivity
          case "TASK_MGR":     Process.Start("taskmgr.exe"); return true;
          case "OPEN_CALC":    Process.Start("calc.exe"); return true;
          case "SHOW_DESK":    Combo(0x5B, 0x44); return true; // Win+D
          case "WIN_SETTINGS": Process.Start("ms-settings:"); return true;
          case "COPY":         Combo(0x11, 0x43); return true; // Ctrl+C
          case "PASTE":        Combo(0x11, 0x56); return true; // Ctrl+V
          case "UNDO":         Combo(0x11, 0x5A); return true; // Ctrl+Z
          case "ALT_TAB":      Combo(0x12, 0x09); return true; // Alt+Tab
          case "CLOSE_TAB":    Combo(0x11, 0x57); return true; // Ctrl+W
          case "BROWSER_BACK": Tap(0xA6); return true;
          case "BROWSER_FWD":  Tap(0xA7); return true;
          case "SLEEP_DISP":
            SendMessageW((IntPtr)0xFFFF, 0x0112, (IntPtr)0xF170, (IntPtr)2); // SC_MONITORPOWER off
            return true;
          default: return false;
        }
      } catch {
        return false;
      }
    }
  }
}
