using System;
using System.Diagnostics;
using System.IO;
using System.Security.Cryptography;
using System.Threading.Tasks;

internal static class NativeHost
{
    private static int Main(string[] args)
    {
        if (args.Length == 1 && args[0] == "--public-key")
        {
            using (var rsa = new RSACryptoServiceProvider(2048))
            {
                rsa.PersistKeyInCsp = false;
                Console.Write(rsa.ToXmlString(false));
            }
            return 0;
        }
        string directory = AppDomain.CurrentDomain.BaseDirectory;
        string root = Path.GetFullPath(Path.Combine(directory, "..", ".."));
        try
        {
            using (var python = Process.Start(new ProcessStartInfo
            {
                FileName = Path.Combine(root, ".venv", "Scripts", "python.exe"),
                Arguments = "\"" + Path.Combine(directory, "native_host.py") + "\"",
                WorkingDirectory = root,
                UseShellExecute = false,
                CreateNoWindow = true,
                RedirectStandardInput = true,
                RedirectStandardOutput = true,
                RedirectStandardError = true
            }))
            {
                var input = Task.Run(() =>
                {
                    try
                    {
                        var source = Console.OpenStandardInput();
                        var destination = python.StandardInput.BaseStream;
                        var buffer = new byte[65536];
                        int count;
                        while ((count = source.Read(buffer, 0, buffer.Length)) > 0)
                        {
                            destination.Write(buffer, 0, count);
                            destination.Flush();
                        }
                        python.StandardInput.Close();
                    }
                    catch (IOException) { }
                    catch (ObjectDisposedException) { }
                });
                var errors = python.StandardError.ReadToEndAsync();
                python.StandardOutput.BaseStream.CopyTo(Console.OpenStandardOutput());
                python.WaitForExit();
                return python.ExitCode;
            }
        }
        catch (Exception error)
        {
            Console.Error.WriteLine(error.Message);
            return 1;
        }
    }
}
