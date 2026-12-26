using System;
using System.Drawing;
using System.IO;
using System.Net;
using System.Text;
using System.Threading;
using System.Windows.Forms;
using Microsoft.Win32;
using MetroSlashNative;

namespace MetroSlashDeck {
  public class DeckForm : Form {
    private TextBox _ipBox;
    private Label _statusLbl;
    private Label _statsLbl;
    private Label _macroLbl;
    private CheckBox _autoStartChk;
    private NotifyIcon _tray;
    private volatile bool _running = true;
    private volatile bool _allowClose = false;
    private string _espIp = "192.168.100.145";
    private readonly string _cfgPath;

    public DeckForm(string initialIp) {
      _cfgPath = Path.Combine(AppDomain.CurrentDomain.BaseDirectory, "deck_config.ini");
      LoadConfig();
      if (!string.IsNullOrWhiteSpace(initialIp)) _espIp = initialIp.Trim();

      Text = "MetroSlashOS // PC Deck Agent v4.1";
      Size = new Size(440, 290);
      FormBorderStyle = FormBorderStyle.FixedSingle;
      MaximizeBox = false;
      StartPosition = FormStartPosition.CenterScreen;
      BackColor = Color.FromArgb(14, 14, 16);
      ForeColor = Color.FromArgb(242, 242, 244);
      Font = new Font("Segoe UI", 9.5f);

      var title = new Label {
        Text = "METROSLASHOS // PC MONITOR & MACRO DECK",
        ForeColor = Color.FromArgb(215, 25, 33),
        Font = new Font("Consolas", 10.5f, FontStyle.Bold),
        Location = new Point(16, 14),
        AutoSize = true
      };
      Controls.Add(title);

      var ipLbl = new Label {
        Text = "IP del ESP32-S3:",
        Location = new Point(16, 46),
        AutoSize = true
      };
      Controls.Add(ipLbl);

      _ipBox = new TextBox {
        Text = _espIp,
        Location = new Point(130, 43),
        Width = 180,
        BackColor = Color.FromArgb(24, 24, 28),
        ForeColor = Color.White,
        BorderStyle = BorderStyle.FixedSingle
      };
      Controls.Add(_ipBox);

      var saveBtn = new Button {
        Text = "Aplicar IP",
        Location = new Point(320, 41),
        Size = new Size(92, 26),
        FlatStyle = FlatStyle.Flat,
        BackColor = Color.FromArgb(215, 25, 33),
        ForeColor = Color.White
      };
      saveBtn.FlatAppearance.BorderSize = 0;
      saveBtn.Click += (s, e) => {
        _espIp = _ipBox.Text.Trim();
        SaveConfig();
        SetStatus("IP actualizada -> " + _espIp, Color.FromArgb(255, 165, 2));
      };
      Controls.Add(saveBtn);

      _statusLbl = new Label {
        Text = "Conectando con ESP32-S3...",
        ForeColor = Color.FromArgb(255, 165, 2),
        Font = new Font("Consolas", 9.5f, FontStyle.Bold),
        Location = new Point(16, 82),
        Size = new Size(396, 22)
      };
      Controls.Add(_statusLbl);

      _statsLbl = new Label {
        Text = "CPU --% | RAM --% | DISCO --% | RED -- KB/s",
        ForeColor = Color.FromArgb(210, 210, 215),
        Font = new Font("Consolas", 9f),
        Location = new Point(16, 108),
        Size = new Size(396, 42)
      };
      Controls.Add(_statsLbl);

      _macroLbl = new Label {
        Text = "Último macro: esperando pulsación en ESP32...",
        ForeColor = Color.FromArgb(145, 145, 155),
        Font = new Font("Consolas", 9f),
        Location = new Point(16, 156),
        Size = new Size(396, 22)
      };
      Controls.Add(_macroLbl);

      _autoStartChk = new CheckBox {
        Text = "Iniciar automáticamente con Windows",
        Location = new Point(16, 186),
        AutoSize = true,
        Checked = IsAutoStartEnabled()
      };
      _autoStartChk.CheckedChanged += (s, e) => SetAutoStart(_autoStartChk.Checked);
      Controls.Add(_autoStartChk);

      var hideBtn = new Button {
        Text = "Ocultar en Bandeja",
        Location = new Point(16, 216),
        Size = new Size(190, 28),
        FlatStyle = FlatStyle.Flat,
        BackColor = Color.FromArgb(36, 36, 42),
        ForeColor = Color.White
      };
      hideBtn.FlatAppearance.BorderColor = Color.FromArgb(70, 70, 80);
      hideBtn.Click += (s, e) => Hide();
      Controls.Add(hideBtn);

      var exitBtn = new Button {
        Text = "Cerrar Agente",
        Location = new Point(222, 216),
        Size = new Size(190, 28),
        FlatStyle = FlatStyle.Flat,
        BackColor = Color.FromArgb(55, 22, 26),
        ForeColor = Color.White
      };
      exitBtn.FlatAppearance.BorderColor = Color.FromArgb(150, 35, 45);
      exitBtn.Click += (s, e) => QuitApp();
      Controls.Add(exitBtn);

      SetupTray();

      FormClosing += (s, e) => {
        if (!_allowClose && e.CloseReason == CloseReason.UserClosing) {
          e.Cancel = true;
          Hide();
          _tray.ShowBalloonTip(1600, "MetroSlashOS Deck", "Sigue activo en la bandeja del sistema.", ToolTipIcon.Info);
        }
      };

      var bg = new Thread(WorkerLoop) { IsBackground = true };
      bg.Start();
    }

    private void SetupTray() {
      var bmp = new Bitmap(16, 16);
      using (var g = Graphics.FromImage(bmp)) {
        g.Clear(Color.FromArgb(14, 14, 16));
        using (var br = new SolidBrush(Color.FromArgb(215, 25, 33))) {
          g.FillEllipse(br, 2, 2, 12, 12);
        }
      }
      var menu = new ContextMenuStrip();
      menu.Items.Add("Mostrar Panel", null, (s, e) => { Show(); WindowState = FormWindowState.Normal; Activate(); });
      menu.Items.Add("Salir", null, (s, e) => QuitApp());

      _tray = new NotifyIcon {
        Icon = Icon.FromHandle(bmp.GetHicon()),
        Text = "MetroSlashOS PC Deck Agent",
        ContextMenuStrip = menu,
        Visible = true
      };
      _tray.DoubleClick += (s, e) => { Show(); WindowState = FormWindowState.Normal; Activate(); };
    }

    private void QuitApp() {
      _running = false;
      _allowClose = true;
      if (_tray != null) { _tray.Visible = false; _tray.Dispose(); }
      Close();
      Application.Exit();
    }

    private void LoadConfig() {
      try {
        if (File.Exists(_cfgPath)) {
          string v = File.ReadAllText(_cfgPath).Trim();
          if (!string.IsNullOrWhiteSpace(v)) _espIp = v;
        }
      } catch { }
    }

    private void SaveConfig() {
      try { File.WriteAllText(_cfgPath, _espIp); } catch { }
    }

    private static bool IsAutoStartEnabled() {
      try {
        using (var k = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Run", false)) {
          return k != null && k.GetValue("MetroSlashDeck") != null;
        }
      } catch { return false; }
    }

    private static void SetAutoStart(bool enable) {
      try {
        using (var k = Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Run", true)) {
          if (k == null) return;
          if (enable) k.SetValue("MetroSlashDeck", "\"" + Application.ExecutablePath + "\" --tray");
          else        k.DeleteValue("MetroSlashDeck", false);
        }
      } catch { }
    }

    private void SetStatus(string text, Color col) {
      if (IsDisposed) return;
      try { BeginInvoke((Action)(() => { _statusLbl.Text = text; _statusLbl.ForeColor = col; })); } catch { }
    }

    private void WorkerLoop() {
      ServicePointManager.Expect100Continue = false;
      int tick = 0;
      NativeHost.CollectTelemetry(); // prime CPU & Net deltas

      while (_running) {
        string ip = _espIp;
        // 1. Poll pending macros every 250ms for instant tactile feel
        try {
          var req = (HttpWebRequest)WebRequest.Create("http://" + ip + "/api/deck_poll");
          req.Timeout = 1200;
          req.ReadWriteTimeout = 1200;
          using (var resp = (HttpWebResponse)req.GetResponse())
          using (var sr = new StreamReader(resp.GetResponseStream())) {
            string cmd = sr.ReadToEnd().Trim();
            if (!string.IsNullOrEmpty(cmd) && cmd != "NONE") {
              bool ok = NativeHost.ExecuteMacro(cmd);
              string mTxt = string.Format("Último macro [{0:HH:mm:ss}]: {1} ({2})", DateTime.Now, cmd, ok ? "OK" : "ERR");
              try { BeginInvoke((Action)(() => _macroLbl.Text = mTxt)); } catch { }
            }
          }
          if ((tick % 5) == 0) {
            var snap = NativeHost.CollectTelemetry();
            string form = string.Format(
              "name={0}&cpu={1}&ram={2}&used10={3}&tot10={4}&disk={5}&dn={6}&up={7}&upm={8}&app={9}",
              Uri.EscapeDataString(snap.PcName), snap.CpuPct, snap.RamPct,
              snap.RamUsedGb10, snap.RamTotalGb10, snap.DiskPct,
              snap.NetDownKBs, snap.NetUpKBs, snap.UptimeMin,
              Uri.EscapeDataString(snap.ActiveApp));
            byte[] data = Encoding.UTF8.GetBytes(form);
            var preq = (HttpWebRequest)WebRequest.Create("http://" + ip + "/api/pc_stats");
            preq.Method = "POST";
            preq.ContentType = "application/x-www-form-urlencoded";
            preq.ContentLength = data.Length;
            preq.Timeout = 1500;
            using (var st = preq.GetRequestStream()) st.Write(data, 0, data.Length);
            using (var presp = (HttpWebResponse)preq.GetResponse()) { }

            string stLine = string.Format("CPU {0}%  |  RAM {1}% ({2}.{3}/{4}.{5} GB)  |  DISCO {6}%\nRED: ↓ {7} KB/s  ↑ {8} KB/s  |  APP: {9}",
              snap.CpuPct, snap.RamPct, snap.RamUsedGb10 / 10, snap.RamUsedGb10 % 10,
              snap.RamTotalGb10 / 10, snap.RamTotalGb10 % 10, snap.DiskPct,
              snap.NetDownKBs, snap.NetUpKBs, snap.ActiveApp);
            SetStatus("CONECTADO A ESP32-S3 (" + ip + ")", Color.FromArgb(46, 213, 115));
            try { BeginInvoke((Action)(() => _statsLbl.Text = stLine)); } catch { }
          }
        } catch {
          SetStatus("ESPERANDO ESP32-S3 EN " + ip + " (reintentando...)", Color.FromArgb(255, 165, 2));
        }
        tick++;
        Thread.Sleep(250);
      }
    }

    [STAThread]
    public static void Main(string[] args) {
      Application.EnableVisualStyles();
      Application.SetCompatibleTextRenderingDefault(false);
      string ip = "";
      bool startTray = false;
      foreach (var a in args) {
        if (a == "--tray") startTray = true;
        else if (!a.StartsWith("-")) ip = a;
      }
      var f = new DeckForm(ip);
      if (startTray) {
        f.WindowState = FormWindowState.Minimized;
        f.ShowInTaskbar = true;
        f.Load += (s, e) => f.Hide();
      }
      Application.Run(f);
    }
  }
}
