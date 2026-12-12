using System.Reflection;
using System.Runtime.CompilerServices;
var dir = args[0];
AppDomain.CurrentDomain.AssemblyResolve += (s, e) => {
    var p = Path.Combine(dir, new AssemblyName(e.Name).Name + ".dll");
    return File.Exists(p) ? Assembly.LoadFrom(p) : null;
};
return Run.Go(args);

static class Run {
    static Type T(string asm, string name) => Assembly.LoadFrom(Path.Combine(Dir, asm + ".dll")).GetType(name, true);
    static string Dir;
    [MethodImpl(MethodImplOptions.NoInlining)]
    public static int Go(string[] args) {
        Dir = args[0];
        if (args.Length < 4) {
            var gh = T("WolvenKit.CLI", "WolvenKit.CLI.GenericHost");
            foreach (var mm in gh.GetMethods(BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static | BindingFlags.DeclaredOnly))
                Console.WriteLine($"{mm.Name}({string.Join(", ", mm.GetParameters().Select(p => p.ParameterType.FullName + " " + p.Name))}) -> {mm.ReturnType.FullName}");
            return 0;
        }
        string glb = args[1], animsIn = args[2], animsOut = args[3];
        var ghost = T("WolvenKit.CLI", "WolvenKit.CLI.GenericHost");
        var cb = ghost.GetMethod("CreateHostBuilder", BindingFlags.Public | BindingFlags.NonPublic | BindingFlags.Static);
        object builder = cb.GetParameters().Length == 0 ? cb.Invoke(null, null) : cb.Invoke(null, new object[] { Array.Empty<string>() });
        object host = builder.GetType().GetMethod("Build").Invoke(builder, null);
        var ih = host.GetType().GetInterfaces().First(i => i.Name == "IHost");
        var sp = (IServiceProvider)ih.GetProperty("Services").GetValue(host);
        var iam = T("WolvenKit.Common", "WolvenKit.Common.IArchiveManager");
        object am = sp.GetService(iam);
        if (Environment.GetEnvironmentVariable("WK_LIST") == "1") {
            foreach (var mm in am.GetType().GetMethods().Where(x => !x.Name.StartsWith("get_") && !x.Name.StartsWith("set_") && !x.Name.StartsWith("add_") && !x.Name.StartsWith("remove_")))
                Console.WriteLine($"am.{mm.Name}({string.Join(", ", mm.GetParameters().Select(p => p.ParameterType.Name + " " + p.Name))})");
            return 0;
        }
        var game = Environment.GetEnvironmentVariable("WK_GAME_EXE");
        if (!string.IsNullOrEmpty(game)) {
            var lg = am.GetType().GetMethods().First(x => x.Name == "LoadGameArchives");
            var ps = lg.GetParameters();
            var a = new object[ps.Length];
            a[0] = new FileInfo(game);
            for (int i = 1; i < ps.Length; i++) a[i] = ps[i].HasDefaultValue ? ps[i].DefaultValue : (ps[i].ParameterType == typeof(bool) ? false : null);
            lg.Invoke(am, a);
            Console.WriteLine("game archives loaded");
        }
        var imt = T("WolvenKit.Common", "WolvenKit.Common.Interfaces.IModTools");
        object mt = sp.GetService(imt);
        Console.WriteLine("modtools: " + mt?.GetType().FullName);
        var argsT = T("WolvenKit.Common", "WolvenKit.Common.Model.Arguments.GltfImportArgs");
        var fmtT = T("WolvenKit.Common", "WolvenKit.Common.Model.Arguments.GltfImportAsFormat");
        object ia = Activator.CreateInstance(argsT);
        argsT.GetProperty("ImportFormat").SetValue(ia, Enum.Parse(fmtT, "Anims"));
        for (int i = 4; i + 1 < args.Length; i += 2) {
            var p = argsT.GetProperty(args[i]);
            p.SetValue(ia, Convert.ChangeType(args[i + 1], p.PropertyType));
            Console.WriteLine($"arg {args[i]} = {args[i + 1]}");
        }
        File.Copy(animsIn, animsOut, true);
        var m = mt.GetType().GetMethod("ImportAnims", new[] { typeof(FileInfo), typeof(Stream), argsT });
        bool ok;
        using (var fs = new FileStream(animsOut, FileMode.Open, FileAccess.ReadWrite)) {
            ok = (bool)m.Invoke(mt, new object[] { new FileInfo(glb), fs, ia });
        }
        Console.WriteLine($"ImportAnims ok={ok} out={new FileInfo(animsOut).Length} bytes");
        return ok ? 0 : 1;
    }
}
