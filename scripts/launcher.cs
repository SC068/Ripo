using System;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Text;
using System.Windows.Forms;

[assembly: AssemblyTitle("Ripo")]
[assembly: AssemblyDescription("Ripo Python 源码启动入口")]
[assembly: AssemblyProduct("Ripo")]
[assembly: AssemblyVersion("1.1.0.0")]

internal static class Launcher
{
    // Quote each argument using the Windows CommandLineToArgvW conventions.
    private static string Quote(string value)
    {
        var result = new StringBuilder("\"");
        int slashes = 0;
        foreach (char c in value)
        {
            if (c == '\\') { slashes++; continue; }
            if (c == '"') result.Append('\\', slashes * 2 + 1);
            else result.Append('\\', slashes);
            result.Append(c);
            slashes = 0;
        }
        result.Append('\\', slashes * 2);
        return result.Append('"').ToString();
    }

    [STAThread]
    private static int Main(string[] args)
    {
        string root = AppDomain.CurrentDomain.BaseDirectory;
        try
        {
            string python = Path.Combine(root, ".venv", "Scripts", "pythonw.exe");
            string launch = Path.Combine(root, "launch.py");
            if (!File.Exists(python) || !File.Exists(launch))
                throw new FileNotFoundException("请将Ripo.exe保留在项目目录中，并确保已安装 Python 运行环境（.venv）。");
            var arguments = new StringBuilder(Quote(launch));
            foreach (string arg in args) arguments.Append(' ').Append(Quote(arg));
            using (Process process = Process.Start(new ProcessStartInfo
            {
                FileName = python,
                Arguments = arguments.ToString(),
                WorkingDirectory = root,
                UseShellExecute = false,
                CreateNoWindow = true
            })) { }
            return 0;
        }
        catch (Exception error)
        {
            MessageBox.Show(error.Message, "Ripo启动失败", MessageBoxButtons.OK, MessageBoxIcon.Error);
            return 1;
        }
    }
}
