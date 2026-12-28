// Ayu Desktop, 2026-12-21. AGPL-3.0. Installer and uninstaller for this edition only.

using System;

using System.Collections.Generic;

using System.Drawing;

using System.IO;

using System.IO.Compression;

using System.Linq;

using System.Reflection;

using System.Security.Cryptography;

using System.Text;

using System.Diagnostics;
using System.Net;
using System.Security.Cryptography.X509Certificates;

using Microsoft.Win32;

using System.Windows.Forms;

using System.Runtime.InteropServices;

[assembly: AssemblyTitle("阿虞桌面")]

[assembly: AssemblyProduct("阿虞桌面")]

[assembly: AssemblyVersion("1.0.2")]

[assembly: AssemblyFileVersion("1.0.2")]



// Microsoft's Evergreen runtime is separate from Edge and from the app payload.
// Source: learn.microsoft.com/microsoft-edge/webview2/concepts/distribution
static class WebView2Prerequisite {
    const string Client=@"Software\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    const string Bootstrapper="https://go.microsoft.com/fwlink/p/?LinkId=2124703";
    const int MaxBytes=8*1024*1024, DownloadMilliseconds=60000, InstallMilliseconds=5*60*1000;
    static readonly Version Zero=new Version(0,0,0,0);

    internal static bool HasVersion(string value) {
        Version version;
        return Version.TryParse(value,out version)&&version.Build>=0&&version.Revision>=0&&version.CompareTo(Zero)>0;
    }
    static bool Registered(RegistryHive hive,RegistryView view) {
        try {
            using(var root=RegistryKey.OpenBaseKey(hive,view))
            using(var key=root.OpenSubKey(Client)) return key!=null&&HasVersion(key.GetValue("pv") as string);
        }catch(System.Security.SecurityException){return false;}
        catch(UnauthorizedAccessException){return false;}
        catch(IOException){return false;}
    }
    internal static bool Installed() {
        return Registered(RegistryHive.LocalMachine,RegistryView.Registry32)||
               Registered(RegistryHive.CurrentUser,RegistryView.Default);
    }
    internal static bool AllowedUri(Uri uri) {
        if(uri==null||!uri.IsAbsoluteUri||uri.Scheme!=Uri.UriSchemeHttps||!uri.IsDefaultPort||
           !String.IsNullOrEmpty(uri.UserInfo))return false;
        var host=uri.DnsSafeHost;
        return String.Equals(host,"go.microsoft.com",StringComparison.OrdinalIgnoreCase)||
               String.Equals(host,"download.microsoft.com",StringComparison.OrdinalIgnoreCase)||
               String.Equals(host,"msedge.sf.dl.delivery.mp.microsoft.com",StringComparison.OrdinalIgnoreCase)||
               String.Equals(host,"msedge.dl.delivery.mp.microsoft.com",StringComparison.OrdinalIgnoreCase);
    }
    static void Download(string destination) {
        var uri=new Uri(Bootstrapper);
        var elapsed=Stopwatch.StartNew();
        // Avoid pre-4.7 .NET defaults that otherwise negotiate obsolete TLS.
        ServicePointManager.SecurityProtocol=SecurityProtocolType.Tls12;
        for(int i=0;i<=4;++i) {
            if(!AllowedUri(uri))throw new IOException("Unexpected WebView2 distribution URL.");
            int remaining=DownloadMilliseconds-(int)elapsed.ElapsedMilliseconds;
            if(remaining<=0)throw new TimeoutException();
            var request=(HttpWebRequest)WebRequest.Create(uri);
            request.AllowAutoRedirect=false;
            request.Timeout=Math.Min(15000,remaining);
            request.ReadWriteTimeout=Math.Min(10000,remaining);
            request.UserAgent="AyuDesktopSetup/1.1";
            // Abort even if a server slowly trickles enough data to keep reads alive.
            using(var cancel=new System.Threading.Timer(_=>request.Abort(),null,remaining,System.Threading.Timeout.Infinite))
            using(var response=(HttpWebResponse)request.GetResponse()) {
                int status=(int)response.StatusCode;
                if(status==301||status==302||status==303||status==307||status==308) {
                    var location=response.Headers[HttpResponseHeader.Location];
                    if(String.IsNullOrEmpty(location)||!Uri.TryCreate(uri,location,out uri))
                        throw new IOException("Invalid WebView2 redirect.");
                    continue;
                }
                if(status!=200||response.ContentLength>MaxBytes)throw new IOException("Invalid WebView2 download.");
                using(var from=response.GetResponseStream())
                using(var file=new FileStream(destination,FileMode.CreateNew,FileAccess.Write,FileShare.None)) {
                    byte[] buffer=new byte[32768];int count,total=0;
                    while((count=from.Read(buffer,0,buffer.Length))!=0) {
                        total+=count;
                        if(total>MaxBytes||elapsed.ElapsedMilliseconds>=DownloadMilliseconds)
                            throw new IOException("WebView2 download exceeded limits.");
                        file.Write(buffer,0,count);
                    }
                    if(total==0||(response.ContentLength>=0&&response.ContentLength!=total))
                        throw new IOException("Incomplete WebView2 download.");
                }
                return;
            }
        }
        throw new IOException("Too many WebView2 redirects.");
    }

    [StructLayout(LayoutKind.Sequential)]
    struct TrustFile {
        internal uint size;internal IntPtr path,file,subject;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct TrustData {
        internal uint size;internal IntPtr policy,sip;
        internal uint ui,revocation,choice;internal IntPtr file;
        internal uint action;internal IntPtr state,url;
        internal uint flags,context;internal IntPtr signatureSettings;
    }
    [StructLayout(LayoutKind.Sequential)]
    struct ProviderCertificate {
        internal uint size;internal IntPtr certificate;
    }
    [DllImport("wintrust.dll",ExactSpelling=true)]
    static extern int WinVerifyTrust(IntPtr hwnd,ref Guid policy,ref TrustData data);
    [DllImport("wintrust.dll",ExactSpelling=true)]
    static extern IntPtr WTHelperProvDataFromStateData(IntPtr state);
    [DllImport("wintrust.dll",ExactSpelling=true)]
    static extern IntPtr WTHelperGetProvSignerFromChain(IntPtr data,uint index,[MarshalAs(UnmanagedType.Bool)] bool counterSigner,uint counterIndex);
    [DllImport("wintrust.dll",ExactSpelling=true)]
    static extern IntPtr WTHelperGetProvCertFromChain(IntPtr signer,uint index);
    static bool VerifyPublisher(string path,FileStream guard) {
        var policy=new Guid("00AAC56B-CD44-11D0-8CC2-00C04FC295EE"); // WINTRUST_ACTION_GENERIC_VERIFY_V2
        IntPtr text=IntPtr.Zero,info=IntPtr.Zero;
        var data=new TrustData();
        try {
            text=Marshal.StringToCoTaskMemUni(path);
            var file=new TrustFile{size=(uint)Marshal.SizeOf(typeof(TrustFile)),path=text,
                file=guard.SafeFileHandle.DangerousGetHandle()};
            info=Marshal.AllocHGlobal(Marshal.SizeOf(typeof(TrustFile)));
            Marshal.StructureToPtr(file,info,false);
            data=new TrustData{size=(uint)Marshal.SizeOf(typeof(TrustData)),ui=2,revocation=1,
                choice=1,file=info,action=1,flags=0x80}; // no UI; verify chain revocation except root
            if(WinVerifyTrust(new IntPtr(-1),ref policy,ref data)!=0)return false;
            var provider=WTHelperProvDataFromStateData(data.state);
            if(provider==IntPtr.Zero)return false;
            var signer=WTHelperGetProvSignerFromChain(provider,0,false,0);
            if(signer==IntPtr.Zero)return false;
            var entry=WTHelperGetProvCertFromChain(signer,0);
            if(entry==IntPtr.Zero)return false;
            var cert=(ProviderCertificate)Marshal.PtrToStructure(entry,typeof(ProviderCertificate));
            if(cert.certificate==IntPtr.Zero)return false;
            using(var x509=new X509Certificate2(cert.certificate)) {
                return String.Equals(x509.GetNameInfo(X509NameType.SimpleName,false),
                                     "Microsoft Corporation",StringComparison.Ordinal);
            }
        } finally {
            if(data.state!=IntPtr.Zero){data.action=2;WinVerifyTrust(new IntPtr(-1),ref policy,ref data);}
            if(info!=IntPtr.Zero)Marshal.FreeHGlobal(info);
            if(text!=IntPtr.Zero)Marshal.FreeCoTaskMem(text);
        }
    }
    internal static bool VerifyPublisher(string path) {
        using(var guard=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.Read))
            return VerifyPublisher(path,guard);
    }

    // Injected stages let fixtures assert already-installed, missing and
    // failure paths without a real download, registry write or execution.
    internal static void Ensure(Func<bool> installed,Action install,Func<bool> recheck) {
        if(installed())return;
        install();
        if(!recheck())throw new IOException("\u5fae\u8f6f\u7ec4\u4ef6\u5b89\u88c5\u540e\u672a\u68c0\u6d4b\u5230 WebView2\uff0c\u672a\u66f4\u6539\u963f\u865e\u684c\u9762\u6587\u4ef6\u3002");
    }
    static bool Recheck() {
        for(int i=0;i<10;++i) {
            if(Installed())return true;
            System.Threading.Thread.Sleep(500);
        }
        return Installed();
    }
    internal static void Ensure(Action<string> status) {
        Ensure(Installed,()=>InstallOfficial(status),Recheck);
    }
    static void InstallOfficial(Action<string> status) {
        var folder=Path.Combine(Path.GetTempPath(),"AyuWebView2-"+Guid.NewGuid().ToString("N"));
        var file=Path.Combine(folder,"MicrosoftEdgeWebView2Setup.exe");
        try {
            status("\u7f3a\u5c11 WebView2\uff0c\u6b63\u5728\u4ece\u5fae\u8f6f\u4e0b\u8f7d\u8fd0\u884c\u65f6\u2026");
            try {Directory.CreateDirectory(folder); Download(file);}
            catch(Exception ex) {
                throw new IOException("\u65e0\u6cd5\u4ece\u5fae\u8f6f\u4e0b\u8f7d WebView2\u3002\u8bf7\u68c0\u67e5\u7f51\u7edc\u540e\u91cd\u8bd5\uff0c\u6216\u5148\u4ece\u5fae\u8f6f\u5b98\u7f51\u5b89\u88c5 WebView2\uff1b\u672a\u6539\u52a8\u963f\u865e\u684c\u9762\u6587\u4ef6\u3002",ex);
            }
            // Lock writes/deletes until launch finishes, so the signed file
            // checked by WinTrust is also the exact bootstrapper executed.
            using(var guard=new FileStream(file,FileMode.Open,FileAccess.Read,FileShare.Read)) {
                status("\u6b63\u5728\u9a8c\u8bc1\u5fae\u8f6f\u7ec4\u4ef6\u7684\u6570\u5b57\u7b7e\u540d\u2026");
                bool trusted;
                try {trusted=VerifyPublisher(file,guard);}catch(Exception){trusted=false;}
                if(!trusted)
                    throw new IOException("WebView2 \u7684\u5fae\u8f6f\u6570\u5b57\u7b7e\u540d\u9a8c\u8bc1\u5931\u8d25\uff0c\u672a\u8fd0\u884c\u7ec4\u4ef6\u6216\u66f4\u6539\u963f\u865e\u684c\u9762\u6587\u4ef6\u3002");
                status("\u6b63\u5728\u5b89\u88c5 WebView2 \u8fd0\u884c\u65f6\uff08\u53ef\u80fd\u9700\u8981\u51e0\u5206\u949f\uff09\u2026");
                try {
                    using(var process=Process.Start(new ProcessStartInfo(file,"/silent /install"){
                        WorkingDirectory=folder,UseShellExecute=false,CreateNoWindow=true,WindowStyle=ProcessWindowStyle.Hidden})) {
                        if(process==null)throw new IOException();
                        if(!process.WaitForExit(InstallMilliseconds)) {
                            try {process.Kill();}catch{}
                            throw new TimeoutException();
                        }
                        if(process.ExitCode!=0)throw new IOException("WebView2 exit: "+process.ExitCode);
                    }
                }catch(Exception ex) {
                    throw new IOException("\u5fae\u8f6f WebView2 \u8fd0\u884c\u65f6\u5b89\u88c5\u5931\u8d25\u6216\u8d85\u65f6\u3002\u8bf7\u91cd\u8bd5\uff0c\u6216\u5148\u4ece\u5fae\u8f6f\u5b98\u7f51\u5b89\u88c5 WebView2\uff1b\u672a\u6539\u52a8\u963f\u865e\u684c\u9762\u6587\u4ef6\u3002",ex);
                }
            }
        }finally{
            try{File.Delete(file);}catch{}
            try{Directory.Delete(folder,false);}catch{}
        }
    }
}

static class Edition {

    const string Name="阿虞桌面", Exe="AyuShell.exe", LegacyExe="LumeShell.exe", Uninstaller="Uninstall.exe";

    const string Registration=@"Software\Microsoft\Windows\CurrentVersion\Uninstall\QingyuDesktop117";

    [DllImport("user32.dll")] static extern bool SetProcessDPIAware();

    static string Registered() {

        using (var k=Registry.CurrentUser.OpenSubKey(Registration)) return k==null?null:k.GetValue("InstallLocation") as string;

    }

    static bool Same(string a,string b){return String.Equals(a,b,StringComparison.OrdinalIgnoreCase);}

    // The earlier Ayu release used the upstream executable filename. Only
    // exact paths within this registered installation are eligible for migration.
    static bool IsAppPath(string path,string dir) {
        return !String.IsNullOrEmpty(dir)&&(Same(path,Path.Combine(dir,Exe))||Same(path,Path.Combine(dir,LegacyExe)));
    }
    static bool HasApp(string dir) {
        return !String.IsNullOrEmpty(dir)&&(File.Exists(Path.Combine(dir,Exe))||File.Exists(Path.Combine(dir,LegacyExe)));
    }
    static IEnumerable<Process> AppProcesses() {
        return Process.GetProcessesByName("AyuShell").Concat(Process.GetProcessesByName("LumeShell"));
    }

    static Stream Resource(string name) {return Assembly.GetExecutingAssembly().GetManifestResourceStream(name);}

    static string Sha(string file){

        using(var s=File.OpenRead(file))using(var h=SHA256.Create())return BitConverter.ToString(h.ComputeHash(s)).Replace("-","").ToLowerInvariant();

    }

    static Dictionary<string,string> Files(string resource="Files") {

        var result=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);

        using(var s=new StreamReader(Resource(resource),Encoding.UTF8)){

            string line;

            while((line=s.ReadLine())!=null)result.Add(line.Substring(66),line.Substring(0,64));

        }

        return result;

    }

    // Retired paths can have several known hashes from earlier shipped builds.
    // Only exact file+digest matches are moved into the transaction backup.
    static IEnumerable<KeyValuePair<string,string>> RetiredFiles() {
        using(var reader=new StreamReader(Resource("RetiredFiles"),Encoding.UTF8)) {
            string line;
            while((line=reader.ReadLine())!=null) {
                if(line.Length<67||line.Substring(64,2)!="  ")throw new InvalidDataException("Invalid retired manifest");
                yield return new KeyValuePair<string,string>(line.Substring(66),line.Substring(0,64));
            }
        }
    }

    static string Below(string dir,string child) {

        var target=Path.GetFullPath(Path.Combine(dir,child.Replace('/','\\')));

        if(!target.StartsWith(dir+"\\",StringComparison.OrdinalIgnoreCase))throw new IOException("文件路径不正确");

        for(var node=Path.GetDirectoryName(target);node!=null;node=Path.GetDirectoryName(node)){

            if(Directory.Exists(node)&&(File.GetAttributes(node)&FileAttributes.ReparsePoint)!=0)throw new IOException("请选择不含目录联接的独立文件夹。");

            if(Same(node,dir))break;

        }

        return target;

    }

    static string[] Links(bool desktop=true){

        var folders=new List<string>{Environment.GetFolderPath(Environment.SpecialFolder.Programs)};

        if(desktop)folders.Add(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory));

        return folders.Where(x=>!String.IsNullOrEmpty(x)).Select(x=>Path.Combine(x,Name+".lnk"))

            .Distinct(StringComparer.OrdinalIgnoreCase).ToArray();

    }

    static void Shortcut(string path,string dir,bool remove){

        if(remove&&!File.Exists(path))return;

        if(!remove&&File.Exists(path))throw new IOException("快捷方式已存在，请先将它改名。\n"+path);

        dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));

        dynamic link=shell.CreateShortcut(path);

        string exe=Path.Combine(dir,Exe);

        if(remove){if(IsAppPath((string)link.TargetPath,dir))File.Delete(path);return;}

        link.TargetPath=exe;link.WorkingDirectory=dir;link.IconLocation=exe+",0";link.Description=Name;link.Save();

    }

    static void EmptyFolders(IEnumerable<string> paths){

        foreach(string p in paths.Distinct(StringComparer.OrdinalIgnoreCase).OrderByDescending(x=>x.Length))

            try{if(Directory.Exists(p)&&!Directory.EnumerateFileSystemEntries(p).Any())Directory.Delete(p,false);}catch(IOException){}

    }

    // A journal describes only the product files touched by this update.
    // User Data, external folders, edited files, and links are never restored.
    const string RollbackJournal=".ayu-rollback-v2";
    sealed class RollbackFile {
        public string Name, OldHash, NewHash;
        public RollbackFile(string name,string oldHash,string newHash){Name=name;OldHash=oldHash;NewHash=newHash;}
    }
    static bool Digest(string value){
        return value=="-"||(value.Length==64&&value.All(c=>(c>='0'&&c<='9')||(c>='a'&&c<='f')));
    }
    static bool ProductRelative(string name){
        if(String.IsNullOrEmpty(name)||name.Length>1024||name.IndexOfAny(new[]{':','\\','\t','\r','\n'})>=0)return false;
        var parts=name.Split('/');
        return !Same(parts[0],"Data")&&!parts[0].StartsWith("AyuBackup-",StringComparison.OrdinalIgnoreCase)&&
            !parts[0].StartsWith("Stage-",StringComparison.OrdinalIgnoreCase)&&parts.All(p=>p.Length>0&&p!="."&&p!=".."&&!p.EndsWith(".")&&!p.EndsWith(" ")&&p.IndexOfAny(Path.GetInvalidFileNameChars())<0);
    }
    static bool OrdinaryFile(string file){
        return File.Exists(file)&&(File.GetAttributes(file)&(FileAttributes.ReparsePoint|FileAttributes.Directory))==0;
    }
    static string LatestRollback(string dir){
        return Directory.GetDirectories(dir,"AyuBackup-*",SearchOption.TopDirectoryOnly)
            .Where(p=>System.Text.RegularExpressions.Regex.IsMatch(Path.GetFileName(p),@"\AAyuBackup-[0-9]{8}-[0-9]{6}-[0-9a-f]{6}\z")
                &&(File.GetAttributes(p)&FileAttributes.ReparsePoint)==0&&OrdinaryFile(Below(p,RollbackJournal)))
            .OrderByDescending(p=>Path.GetFileName(p),StringComparer.Ordinal).FirstOrDefault();
    }
    static List<RollbackFile> ReadRollback(string dir,string backup,Dictionary<string,string> current){
        string marker=Below(backup,RollbackJournal);
        if(!Same(backup,Below(dir,Path.GetFileName(backup)))||!OrdinaryFile(marker)||
            new FileInfo(marker).Length>2097152)throw new IOException("Rollback journal missing or invalid.");
        if((File.GetAttributes(backup)&FileAttributes.ReparsePoint)!=0)throw new IOException("Rollback backup is a link.");
        var lines=File.ReadAllLines(marker,Encoding.UTF8);
        if(lines.Length<2||lines.Length>12000||lines[0]!="Ayu Desktop rollback journal v2")throw new IOException("Invalid rollback journal.");
        var names=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        var entries=new List<RollbackFile>();
        var former=RetiredFiles().GroupBy(x=>x.Key,StringComparer.OrdinalIgnoreCase)
            .ToDictionary(x=>x.Key,x=>x.Select(y=>y.Value).ToArray(),StringComparer.OrdinalIgnoreCase);
        foreach(var line in lines.Skip(1)){
            var p=line.Split('\t');
            if(p.Length!=3||!ProductRelative(p[2])||!Digest(p[0])||!Digest(p[1])||(p[0]=="-"&&p[1]=="-")||!names.Add(p[2]))
                throw new IOException("Invalid rollback record.");
            string name=p[2], old=p[0], next=p[1], expected;
            if(next!="-"){
                if(!current.TryGetValue(name,out expected)||!Same(next,expected))throw new IOException("Unexpected installed product file.");
            }else{
                string[] allowed;
                if(current.ContainsKey(name)||!former.TryGetValue(name,out allowed)||!allowed.Any(h=>Same(h,old)))
                    throw new IOException("Unexpected retired file.");
            }
            var live=Below(dir,name);var saved=Below(backup,name);
            if(next=="-"?(File.Exists(live)||Directory.Exists(live)):(!OrdinaryFile(live)||!Same(next,Sha(live))))
                throw new IOException("Current file has changed: "+name);
            if(old!="-"&&(!OrdinaryFile(saved)||!Same(old,Sha(saved))))
                throw new IOException("Backup checksum mismatch: "+name);
            entries.Add(new RollbackFile(name,old,next));
        }
        if(current.Keys.Any(n=>!names.Contains(n))||!entries.Any(x=>Same(x.Name,Exe)&&x.OldHash!="-"))
            throw new IOException("The backup is not a complete previous program version.");
        return entries;
    }
    static void RestoreBackup(string dir,string backup,Dictionary<string,string> current){
        var entries=ReadRollback(dir,backup,current);
        string stage=Below(dir,"Stage-Rollback-"+Guid.NewGuid().ToString("N"));
        Directory.CreateDirectory(stage);
        var savedCurrent=new List<Tuple<string,string>>();
        var restored=new List<string>();
        var stageDirs=new List<string>();
        try {
            foreach(var item in entries){
                string live=Below(dir,item.Name), held=Below(stage,item.Name), saved=Below(backup,item.Name);
                // Recheck at the mutation boundary; never overwrite an unknown file.
                if(item.NewHash!="-"){
                    if(!OrdinaryFile(live)||!Same(Sha(live),item.NewHash))throw new IOException("Current file changed: "+item.Name);
                    Directory.CreateDirectory(Path.GetDirectoryName(held));File.Move(live,held);
                    savedCurrent.Add(Tuple.Create(held,live));
                    for(var d=Path.GetDirectoryName(held);d!=null&&!Same(d,stage);d=Path.GetDirectoryName(d))stageDirs.Add(d);
                }
                if(item.OldHash!="-"){
                    if(!OrdinaryFile(saved)||!Same(Sha(saved),item.OldHash))throw new IOException("Backup changed: "+item.Name);
                    Directory.CreateDirectory(Path.GetDirectoryName(live));
                    using(var input=new FileStream(saved,FileMode.Open,FileAccess.Read,FileShare.Read))
                    using(var output=new FileStream(live,FileMode.CreateNew,FileAccess.Write,FileShare.None)){
                        restored.Add(live);input.CopyTo(output);
                    }
                    if(!Same(Sha(live),item.OldHash))throw new IOException("Restored checksum mismatch: "+item.Name);
                }
            }
            File.Move(Below(backup,RollbackJournal),Below(backup,RollbackJournal+".consumed"));
        }catch(Exception ex){
            bool complete=true;
            foreach(var file in restored.AsEnumerable().Reverse())try{File.Delete(file);}catch{complete=false;}
            foreach(var pair in savedCurrent.AsEnumerable().Reverse())try{File.Move(pair.Item1,pair.Item2);}catch{complete=false;}
            throw new IOException((complete?"Rollback failed; the current version was retained.":"Rollback incomplete; keep the recovery directory: "+stage),ex);
        }
        // Cleanup precisely the files we moved into the unique stage, not an arbitrary directory tree.
        foreach(var pair in savedCurrent)try{File.Delete(pair.Item1);}catch{}
        foreach(var folder in stageDirs.Distinct().OrderByDescending(d=>d.Length))try{Directory.Delete(folder,false);}catch{}
        try{Directory.Delete(stage,false);}catch{}
    }

#if UNINSTALL
    static int Rollback(string[] args){
        string dir=Registered();
        if(String.IsNullOrEmpty(dir)||!Same(dir,Path.GetFullPath(dir))||Same(dir,Path.GetPathRoot(dir)))throw new IOException("No registered installation.");
        string source=Below(dir,Uninstaller), current=Application.ExecutablePath;
        if(!OrdinaryFile(source)||!OrdinaryFile(current)||!Same(Sha(source),Sha(current)))throw new IOException("Rollback helper mismatch.");
        if(args.Length==1&&args[0]=="--rollback"&&Same(source,current)){
            if(LatestRollback(dir)==null)throw new IOException("No verified previous version.");
            var temp=Path.Combine(Path.GetTempPath(),"AyuRollback-"+Guid.NewGuid().ToString("N")+".exe");
            File.Copy(source,temp,false);
            Process.Start(new ProcessStartInfo(temp,"--rollback-run "+Process.GetCurrentProcess().Id){UseShellExecute=false,WorkingDirectory=Path.GetTempPath()});
            return 0;
        }
        int pid;
        if(args.Length!=2||args[0]!="--rollback-run"||!Int32.TryParse(args[1],out pid)||Same(source,current))return 2;
        try{using(var parent=Process.GetProcessById(pid))if(!parent.WaitForExit(10000))throw new IOException("Rollback helper is still running.");}catch(ArgumentException){}
        bool stopped=false;
        for(int i=0;i<120;i++){
            stopped=true;
            foreach(var p in AppProcesses()){
                using(p){
                    string name=null;try{name=p.MainModule.FileName;}catch{}
                    if(IsAppPath(name,dir))stopped=false;
                }
            }
            if(stopped)break;
            System.Threading.Thread.Sleep(250);
        }
        if(!stopped)throw new IOException("Close Ayu Desktop before rollback.");
        var backup=LatestRollback(dir);
        if(backup==null)throw new IOException("No verified previous version.");
        var files=Files();files.Add(Uninstaller,Sha(source));
        RestoreBackup(dir,backup,files);
        MessageBox.Show("\u5df2\u56de\u9000\u5230\u4e0a\u4e00\u4e2a\u7248\u672c\uff0c\u4e2a\u4eba\u6570\u636e\u5df2\u4fdd\u7559\u3002\u8bf7\u91cd\u65b0\u6253\u5f00\u963f\u865e\u684c\u9762\u3002",Name,MessageBoxButtons.OK,MessageBoxIcon.Information);
        return 0;
    }

    static int Remove(string[] args){

        string dir=Registered();

        if(String.IsNullOrEmpty(dir)||!Same(dir,Path.GetFullPath(dir))||Same(dir,Path.GetPathRoot(dir)))throw new IOException("找不到本版本的安装位置。");

        string source=Below(dir,Uninstaller), current=Application.ExecutablePath;

        string app=Below(dir,Exe);

        if(!File.Exists(source)||!Same(Sha(source),Sha(current)))throw new IOException("卸载程序与安装记录不一致。");

        if(args.Length==0){

            if(!Same(source,current))return 2;

            if(MessageBox.Show("卸载阿虞桌面？\n只移除本版本的程序文件和快捷方式，保留个人设置与数据。",Name,MessageBoxButtons.OKCancel,MessageBoxIcon.Question)!=DialogResult.OK)return 0;

            foreach(var p in AppProcesses()) {

                string filename=null;try{filename=p.MainModule.FileName;}catch{}

                if(IsAppPath(filename,dir))throw new IOException("请从系统托盘退出阿虞桌面，然后再卸载。");

            }

            string temp=Path.Combine(Path.GetTempPath(),"Ayu-"+Guid.NewGuid().ToString("N")+".exe");

            File.Copy(source,temp,false);

            Process.Start(new ProcessStartInfo(temp,"--remove "+Process.GetCurrentProcess().Id){UseShellExecute=false,WorkingDirectory=Path.GetTempPath()});

            return 0;

        }

        int pid;

        if(args.Length!=2||args[0]!="--remove"||!Int32.TryParse(args[1],out pid)||Same(source,current))return 2;

        try{using(var parent=Process.GetProcessById(pid))parent.WaitForExit(5000);}catch(ArgumentException){}

        var dirs=new List<string>();

        foreach(var item in Files()){

            string path=Below(dir,item.Key);

            if(File.Exists(path)&&(File.GetAttributes(path)&FileAttributes.ReparsePoint)==0&&Sha(path)==item.Value)File.Delete(path);

            for(string d=Path.GetDirectoryName(path);d!=null&&!Same(d,dir);d=Path.GetDirectoryName(d))dirs.Add(d);

        }

        foreach(string path in Links())Shortcut(path,dir,true);

        using(var run=Registry.CurrentUser.OpenSubKey(@"Software\Microsoft\Windows\CurrentVersion\Run",true)){

            if(run!=null&&((run.GetValue("QingyuDesktop") as string)??"").StartsWith("\""+app+"\"",StringComparison.OrdinalIgnoreCase))run.DeleteValue("QingyuDesktop",false);

        }

        try {

            dynamic scheduler=Activator.CreateInstance(Type.GetTypeFromProgID("Schedule.Service"));

            scheduler.Connect();dynamic folder=scheduler.GetFolder("\\");

            string task="QingyuDesktop Startup ("+Environment.UserName+")";

            dynamic entry=folder.GetTask(task);

            if(Same((string)entry.Definition.Actions.Item(1).Path,app))folder.DeleteTask(task,0);

        }catch(COMException){}

        File.Delete(source);

        Registry.CurrentUser.DeleteSubKey(Registration,false);

        dirs.Add(dir);EmptyFolders(dirs);

        MessageBox.Show("阿虞桌面已卸载。已保留个人数据和改动过的文件。",Name);

        return 0;

    }

#else

    static string Extract(string target,Action<int> progress) {

        var dir=Path.GetFullPath(target.Trim()).TrimEnd('\\');

        if(!Path.IsPathRooted(target.Trim())||dir.Length<4||dir.Length>130||dir[1]!=':'||dir[2]!='\\'||Same(Path.GetPathRoot(dir),dir+"\\")||dir.IndexOf(':',2)>=0)

            throw new IOException("请在本地磁盘上选择独立的程序文件夹。");

        if(Directory.Exists(dir)&&Directory.EnumerateFileSystemEntries(dir).Any())

            throw new IOException("目标文件夹非空，请选择新的文件夹，避免覆盖已有程序。");

        var manifest=Files();var made=new List<string>();

        bool existed=Directory.Exists(dir);

        try {

            Directory.CreateDirectory(dir);

            using(var stream=Resource("Payload"))using(var zip=new ZipArchive(stream,ZipArchiveMode.Read)){

                int count=0;

                foreach(var pair in manifest){

                    var name=pair.Key;

                    var path=Below(dir,name);

                    Directory.CreateDirectory(Path.GetDirectoryName(path));

                    using(var output=new FileStream(path,FileMode.CreateNew,FileAccess.Write,FileShare.None)){

                        made.Add(path);

                        if(name.StartsWith("ui-recovery/",StringComparison.Ordinal)){

                            using(var input=File.OpenRead(Below(dir,"ui/"+name.Substring(12))))input.CopyTo(output);

                        }else{

                            var entry=zip.GetEntry(name);

                            if(entry==null)throw new InvalidDataException(name);

                            using(var input=entry.Open())input.CopyTo(output);

                        }

                    }

                    if(!Same(Sha(path),pair.Value))throw new InvalidDataException("文件校验失败\n"+name);

                    if(++count%14==0)progress(96*count/manifest.Count);

                }

            }

            progress(100);return dir;

        }catch{

            var empty=new List<string>();

            foreach(var f in made){

                try{File.Delete(f);}catch{}

                for(string d=Path.GetDirectoryName(f);d!=null&&!Same(d,dir);d=Path.GetDirectoryName(d))empty.Add(d);

            }

            if(!existed)empty.Add(dir);EmptyFolders(empty);throw;

        }

    }

    static void CheckStopped(string dir){

        string app=Below(dir,Exe);

        foreach(var p in AppProcesses()){

            string file=null;try{file=p.MainModule.FileName;}catch{}

            if(IsAppPath(file,dir))throw new IOException("请先从系统托盘退出阿虞桌面，再点重试。");

        }

    }

    // Retain the rollback from this successful update. Never prune while
    // files are being replaced or while rollback is still possible.
    static bool BackupCleanupIncomplete;
    static bool BackupName(string name){
        if(!System.Text.RegularExpressions.Regex.IsMatch(name,@"\AAyuBackup-[0-9]{8}-[0-9]{6}-[0-9a-f]{6}\z",System.Text.RegularExpressions.RegexOptions.CultureInvariant))return false;
        DateTime stamp;
        return DateTime.TryParseExact(name.Substring(10,15),"yyyyMMdd-HHmmss",
            System.Globalization.CultureInfo.InvariantCulture,System.Globalization.DateTimeStyles.None,out stamp);
    }
    static bool OrdinaryBackupTree(string path){
        var attributes=File.GetAttributes(path);
        if((attributes&FileAttributes.ReparsePoint)!=0)return false;
        if((attributes&FileAttributes.Directory)==0)return true;
        return Directory.EnumerateFileSystemEntries(path).All(OrdinaryBackupTree);
    }
    const string BackupMarker=".ayu-backup";
    const string BackupMarkerText="Ayu Desktop rollback backup v1";
    static bool RecognizedBackup(string path){
        var marker=Below(path,BackupMarker);
        if(File.Exists(marker)&&new FileInfo(marker).Length<128&&File.ReadAllText(marker,Encoding.UTF8)==BackupMarkerText)return true;
        foreach(var noteName in new[]{"AYU.md","QINGYU.md"}){
            var note=Below(path,noteName);
            if(!File.Exists(note))continue;
            string title=File.ReadLines(note,Encoding.UTF8).FirstOrDefault()??"";
            if(title.StartsWith("# 阿虞桌面 ")||title.StartsWith("# 轻屿桌面 "))return true;
        }
        return false;
    }
    static void DeleteOrdinaryBackupTree(string path){
        // Check each entry again immediately before deleting it; do not follow links.
        var attributes=File.GetAttributes(path);
        if((attributes&FileAttributes.ReparsePoint)!=0)throw new IOException("Backup contains a link.");
        if((attributes&FileAttributes.Directory)!=0){
            foreach(var child in Directory.GetFileSystemEntries(path))DeleteOrdinaryBackupTree(child);
            Directory.Delete(path,false);
        }else File.Delete(path);
    }
    static bool PruneOldBackups(string dir,string keep){
        try{
            if(!Directory.Exists(keep)||!Same(keep,Below(dir,Path.GetFileName(keep)))||
               !BackupName(Path.GetFileName(keep))||!OrdinaryBackupTree(keep)||
               !Directory.EnumerateFileSystemEntries(keep).Any(x=>!Same(Path.GetFileName(x),BackupMarker)))return false;
            bool complete=true;
            foreach(var candidate in Directory.GetDirectories(dir,"AyuBackup-*",SearchOption.TopDirectoryOnly)){
                string name=Path.GetFileName(candidate);
                if(!BackupName(name)||Same(candidate,keep))continue;
                try{
                    var checkedPath=Below(dir,name);
                    if(!Same(candidate,checkedPath)||!OrdinaryBackupTree(checkedPath)||!RecognizedBackup(checkedPath)){
                        complete=false;continue;
                    }
                    DeleteOrdinaryBackupTree(checkedPath);
                }catch(IOException){complete=false;}
                catch(UnauthorizedAccessException){complete=false;}
                catch(System.Security.SecurityException){complete=false;}
            }
            return complete;
        }catch(IOException){return false;}
        catch(UnauthorizedAccessException){return false;}
        catch(System.Security.SecurityException){return false;}
    }

    static string UpdateFiles(string dir,Action<int> progress,Action finish){

        ValidateTarget(dir);

        CheckStopped(dir);

        string suffix=DateTime.Now.ToString("yyyyMMdd-HHmmss")+"-"+Guid.NewGuid().ToString("N").Substring(0,6);

        string stage=Below(dir,"Stage-"+suffix), backup=Below(dir,"AyuBackup-"+suffix);

        if(Directory.Exists(stage)||Directory.Exists(backup))throw new IOException("备份目录已存在。");

        Extract(stage,p=>progress(p*6/10));

        var files=Files();var dirs=new List<string>();var retiredDirs=new List<string>();

        var replaced=new List<Tuple<string,string>>();
        var rollbackFiles=new List<RollbackFile>();



        try{



            CheckStopped(dir);



            Directory.CreateDirectory(backup);
            File.WriteAllText(Below(backup,BackupMarker),BackupMarkerText,Encoding.UTF8);

            var data=Below(dir,"Data");



            if(Directory.Exists(data)){

                foreach(string f in Directory.GetFiles(data,"*.json*")){

                    string source=Below(dir,Path.Combine("Data",Path.GetFileName(f)));

                    if((File.GetAttributes(source)&FileAttributes.ReparsePoint)!=0)continue;

                    var dest=Below(backup,Path.Combine("Data",Path.GetFileName(f)));

                    Directory.CreateDirectory(Path.GetDirectoryName(dest));File.Copy(source,dest,false);

                }

            }

            int count=0;

            foreach(string name in files.Keys){

                string old=Below(dir,name), saved=Below(backup,name), next=Below(stage,name);

                Directory.CreateDirectory(Path.GetDirectoryName(old));

                string oldHash="-";
                if(File.Exists(old)){

                    if((File.GetAttributes(old)&FileAttributes.ReparsePoint)!=0)throw new IOException("跳过更新，存在文件链接。");

                    Directory.CreateDirectory(Path.GetDirectoryName(saved));

                    oldHash=Sha(old);
                    File.Move(old,saved);replaced.Add(Tuple.Create(saved,old));

                }
                rollbackFiles.Add(new RollbackFile(name,oldHash,files[name]));
                File.Move(next,old);replaced.Add(Tuple.Create(old,next));

                for(string d=Path.GetDirectoryName(next);d!=null&&!Same(d,stage);d=Path.GetDirectoryName(d))dirs.Add(d);

                if(++count%28==0)progress(60+39*count/files.Count);

            }

            // Move only known, hash-matching former product files into the
            // existing rollback backup. Unknown or locally edited files and
            // all user Data remain untouched.
            foreach(var pair in RetiredFiles()){
                if(files.ContainsKey(pair.Key))throw new InvalidDataException("Retired file is still in the install manifest");
                string old=Below(dir,pair.Key), saved=Below(backup,pair.Key);
                if(!File.Exists(old)||(File.GetAttributes(old)&FileAttributes.ReparsePoint)!=0||!Same(Sha(old),pair.Value))continue;
                Directory.CreateDirectory(Path.GetDirectoryName(saved));
                File.Move(old,saved);replaced.Add(Tuple.Create(saved,old));
                rollbackFiles.Add(new RollbackFile(pair.Key,pair.Value,"-"));
                for(string d=Path.GetDirectoryName(old);d!=null&&!Same(d,dir);d=Path.GetDirectoryName(d))retiredDirs.Add(d);
            }

            foreach(var pair in files)if(!Same(Sha(Below(dir,pair.Key)),pair.Value))

                throw new InvalidDataException("写入后校验失败，文件可能被占用。\n"+pair.Key);

            // The journal is created only for a complete replacement. A failed
            // transaction removes it again; historical backups without a journal
            // are preserved but are never presented as a safe one-click rollback.
            if(rollbackFiles.Any(x=>Same(x.Name,Exe)&&x.OldHash!="-")){
                var records=new[]{"Ayu Desktop rollback journal v2"}.Concat(rollbackFiles.Select(x=>x.OldHash+"\t"+x.NewHash+"\t"+x.Name));
                File.WriteAllLines(Below(backup,RollbackJournal),records,new UTF8Encoding(false));
            }
            finish();



        }catch(Exception e){
            try{File.Delete(Below(backup,RollbackJournal));}catch{}



            bool complete=true;

            for(int i=replaced.Count-1;i>=0;--i){

                var item=replaced[i];

                try{File.Move(item.Item1,item.Item2);}catch{complete=false;}



            }



            throw new IOException((complete?"更新已撤销。":"回退未完成，请保留备份并检查文件。")+"\n"+backup+"\n"+e.Message);

        }

        dirs.Add(stage);try{EmptyFolders(dirs);EmptyFolders(retiredDirs);}catch{}

        BackupCleanupIncomplete=!PruneOldBackups(dir,backup);
        progress(100);return backup;

    }

    static string DefaultFolder(){

        string record=Registered();

        if(!String.IsNullOrWhiteSpace(record)){

            try{

                var dir=NormalizeTarget(record);

                if(Directory.Exists(dir)&&ValidateTarget(dir))return dir;

            }catch(ArgumentException){}catch(IOException){}catch(UnauthorizedAccessException){}

        }

        return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"Programs","Ayu Desktop");

    }

    static string NormalizeTarget(string target){

        string text=(target??"").Trim();

        if(text.Length<4||text[1]!=':'||text[2]!='\\')

            throw new IOException("请选择本地硬盘上的独立安装目录。");

        return Path.GetFullPath(text).TrimEnd('\\');

    }

    // A nonempty directory that does not belong to this product is a possible
    // parent selection, never an install destination. Other safety failures
    // (links, downgrade, inaccessible folders) must not be masked.
    sealed class UnknownInstallDirectoryException : IOException {
        public UnknownInstallDirectoryException(string message):base(message){}
    }

    static bool DedicatedFolderName(string dir) {
        string leaf=Path.GetFileName(dir.TrimEnd('\\'));
        return Same(leaf,"阿虞桌面")||Same(leaf,"Ayu Desktop");
    }

    static string ResolveInstallTarget(string target,bool folderPicked) {
        string text=(target??"").Trim();
        if(text.Length<3||text[1]!=':'||text[2]!='\\')
            throw new IOException("请选择本地硬盘上的安装位置。");
        string full=Path.GetFullPath(text), root=Path.GetPathRoot(full);
        bool isRoot=Same(full.TrimEnd('\\'),root.TrimEnd('\\'));
        string dir=isRoot?root:NormalizeTarget(full);
        if(!isRoot) {
            try {
                if(ValidateTargetCore(dir,DedicatedFolderName(dir)||Same(dir,Registered())))return dir;
                // Typing an explicit empty/new destination is still supported.
                if(!folderPicked||DedicatedFolderName(dir))return dir;
            }catch(UnknownInstallDirectoryException) {
                if(DedicatedFolderName(dir))throw;
            }
        }
        // Browsing selects the parent. Never overwrite its existing contents.
        string child=NormalizeTarget(Path.Combine(dir,"阿虞桌面"));
        ValidateTarget(child);
        return child;
    }

    static bool LooksLikeUpgrade(string target){

        try{return ValidateTarget(NormalizeTarget(target));}

        catch(ArgumentException){return false;}

        catch(IOException){return false;}

        catch(UnauthorizedAccessException){return false;}

    }

    static bool ValidateTarget(string dir){return ValidateTargetCore(dir,true);}

    static bool ValidateTargetCore(string dir,bool allowRemains){

        if(String.IsNullOrWhiteSpace(dir)||dir.Length<4||dir.Length>100||dir[1]!=':'||dir[2]!='\\'||

           !Same(Path.GetFullPath(dir),dir)||dir.IndexOf(':',2)>=0||File.Exists(dir))

            throw new IOException("请选择本地磁盘独立安装目录，路径不超过 100 个字符。");

        for(string parent=dir;parent!=null;parent=Path.GetDirectoryName(parent)){

            if(Directory.Exists(parent)&&(File.GetAttributes(parent)&FileAttributes.ReparsePoint)!=0)

                throw new IOException("安装位置含目录联接，请选择普通文件夹。");

        }

        if(!Directory.Exists(dir)||!Directory.EnumerateFileSystemEntries(dir).Any())return false;

        bool known=false;
        foreach(var noteName in new[]{"AYU.md","QINGYU.md"}) {
            var note=Below(dir,noteName);
            if(File.Exists(note)&&(File.GetAttributes(note)&FileAttributes.ReparsePoint)==0) {
                string title=File.ReadLines(note,Encoding.UTF8).FirstOrDefault()??"";
                known|=title.StartsWith("# 阿虞桌面 ")||title.StartsWith("# 轻屿桌面 ");
            }
        }

        foreach(var exeName in new[]{Exe,LegacyExe}) {
            var exe=Below(dir,exeName);
            if(!File.Exists(exe))continue;

            if((File.GetAttributes(exe)&FileAttributes.ReparsePoint)!=0)throw new IOException("主程序为文件链接，请更换位置。");

            var version=FileVersionInfo.GetVersionInfo(exe);

            if(Same(version.ProductName,Name))known=true;

            // The public 1.0.0 release succeeds the known 1.1.7 development
            // builds. Only this bounded product family is exempt from the
            // general downgrade guard; later or unrelated versions remain blocked.
            bool previousDevelopmentBuild=known&&version.FileMajorPart==1&&version.FileMinorPart==1&&
                version.FileBuildPart==7&&version.FilePrivatePart>=0&&version.FilePrivatePart<=29;
            if(known&&!previousDevelopmentBuild&&new Version(version.FileMajorPart,version.FileMinorPart,version.FileBuildPart,version.FilePrivatePart).CompareTo(typeof(Edition).Assembly.GetName().Version)>0)

                throw new IOException("已安装的版本更新，请使用相同或更新版本的安装程序。");

        }

        if(!known){

            var items=Directory.GetFileSystemEntries(dir).Select(x=>Path.GetFileName(x)).ToArray();

            bool remains=allowRemains&&items.All(x=>Same(x,"Data")||x.StartsWith("AyuBackup-")||x.StartsWith("Stage-"));

            if(!remains)throw new UnknownInstallDirectoryException("该安装目录含有其他文件，不能安全覆盖。请选择其他位置或专用空文件夹，原有文件无需删除。");

        }

        return true;

    }

    static bool EnsureShortcut(string path,string dir,string former){

        if(!File.Exists(path)){Shortcut(path,dir,false);return true;}

        if((File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)throw new IOException("快捷方式是文件链接，请先改名。\n"+path);

        dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));

        dynamic link=shell.CreateShortcut(path);

        string target=(string)link.TargetPath;

        if(!IsAppPath(target,dir)&&!IsAppPath(target,former))

            throw new IOException("同名快捷方式指向其他程序，请先改名。\n"+path);

        link.TargetPath=Path.Combine(dir,Exe);link.Arguments="";link.WorkingDirectory=dir;link.IconLocation=Path.Combine(dir,Exe)+",0";link.Description=Name;link.Save();return false;

    }

    static bool ExistingOwnedLink(string path,string dir,string former) {
        if(!File.Exists(path)||(File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0)return false;
        try {
            dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
            dynamic link=shell.CreateShortcut(path);
            return IsAppPath((string)link.TargetPath,dir)||IsAppPath((string)link.TargetPath,former);
        }catch{return false;}
    }

    static void RegisterInstall(string dir,bool desktop,string previous){

        var made=new List<string>();var copies=new Dictionary<string,byte[]>();

        var before=new Dictionary<string,object>();var kinds=new Dictionary<string,RegistryValueKind>();
        // Preserve the user's StartupApproved state. The existing Run value is
        // renamed in-place only if it is this exact installation's legacy command.
        const string RunKey=@"Software\Microsoft\Windows\CurrentVersion\Run";
        const string RunValue="QingyuDesktop";
        string legacyRun="\""+Below(dir,LegacyExe)+"\" --tray-only";
        string newRun="\""+Below(dir,Exe)+"\" --tray-only";
        object formerRun=null;RegistryValueKind formerRunKind=RegistryValueKind.String;
        bool runUpdated=false;

        var values=new Dictionary<string,object>{{"InstallLocation",dir},{"DisplayName",Name},

            {"DisplayVersion","1.0.2"},{"DisplayIcon",Below(dir,Exe)},{"UninstallString","\""+Below(dir,Uninstaller)+"\""},

            {"NoModify",1},{"NoRepair",1},{"EstimatedSize",(int)(Files().Keys.Sum(f=>new FileInfo(Below(dir,f)).Length)/1024)}};

        using(var k=Registry.CurrentUser.CreateSubKey(Registration)){

            foreach(var key in values.Keys){

                var value=k.GetValue(key,null,RegistryValueOptions.DoNotExpandEnvironmentNames);

                if(value!=null){before[key]=value;kinds[key]=k.GetValueKind(key);}

            }

            try{

                var standard=Links(desktop).Concat(Links(true).Where(path=>ExistingOwnedLink(path,dir,previous)||
                    ExistingOwnedLink(Path.Combine(Path.GetDirectoryName(path),"轻屿桌面.lnk"),dir,previous)))
                    .Distinct(StringComparer.OrdinalIgnoreCase);
                foreach(var path in standard){

                    byte[] saved=null;

                    if(File.Exists(path)){

                        if((File.GetAttributes(path)&FileAttributes.ReparsePoint)!=0||new FileInfo(path).Length>1048576)

                            throw new IOException("请先检查同名快捷方式。\n"+path);

                        saved=File.ReadAllBytes(path);

                    }

                    if(EnsureShortcut(path,dir,previous))made.Add(path);else copies[path]=saved;

                }

                // Repair already pinned links for the renamed binary without
                // creating new pins, changing their arguments, or touching any other app.
                var pins=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                    @"Microsoft\Internet Explorer\Quick Launch\User Pinned\TaskBar");
                if(Directory.Exists(pins)&&(File.GetAttributes(pins)&FileAttributes.ReparsePoint)==0) {
                    foreach(var path in Directory.GetFiles(pins,"*.lnk")) {
                        if(!ExistingOwnedLink(path,dir,previous)||new FileInfo(path).Length>1048576)continue;
                        byte[] saved=File.ReadAllBytes(path);
                        dynamic shell=Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
                        dynamic link=shell.CreateShortcut(path);
                        copies[path]=saved;
                        link.TargetPath=Below(dir,Exe);link.WorkingDirectory=dir;
                        link.IconLocation=Below(dir,Exe)+",0";link.Description=Name;link.Save();
                    }
                }
                foreach(var pair in values)k.SetValue(pair.Key,pair.Value);
                using(var run=Registry.CurrentUser.OpenSubKey(RunKey,true)) {
                    if(run!=null&&Same(run.GetValue(RunValue) as string,legacyRun)) {
                        formerRun=run.GetValue(RunValue,null,RegistryValueOptions.DoNotExpandEnvironmentNames);
                        formerRunKind=run.GetValueKind(RunValue);
                        run.SetValue(RunValue,newRun,formerRunKind);runUpdated=true;
                    }
                }

            }catch{
                if(runUpdated)try{using(var run=Registry.CurrentUser.OpenSubKey(RunKey,true))if(run!=null)run.SetValue(RunValue,formerRun,formerRunKind);}catch{}
                foreach(var link in made)try{Shortcut(link,dir,true);}catch{}

                foreach(var copy in copies)try{File.WriteAllBytes(copy.Key,copy.Value);}catch{}

                foreach(var key in values.Keys){

                    if(before.ContainsKey(key))k.SetValue(key,before[key],kinds[key]);else k.DeleteValue(key,false);

                }

                throw;

            }

        }

    }

    static void RemoveFreshPayload(string dir,bool directoryExisted){

        var empty=new List<string>();

        foreach(var pair in Files()){

            try{

                string path=Below(dir,pair.Key);

                if(File.Exists(path)&&(File.GetAttributes(path)&FileAttributes.ReparsePoint)==0&&Same(Sha(path),pair.Value))

                    File.Delete(path);

                for(string node=Path.GetDirectoryName(path);node!=null&&!Same(node,dir);node=Path.GetDirectoryName(node))

                    empty.Add(node);

            }catch(IOException){}catch(UnauthorizedAccessException){}

        }

        if(!directoryExisted)empty.Add(dir);

        EmptyFolders(empty);

    }

    static string Install(string target,bool desktop,Action<int> progress,Action<string> status,out bool upgraded){

        string dir=NormalizeTarget(target);

        string previous=Registered();

        if(!String.IsNullOrWhiteSpace(previous)&&!Same(previous,dir)&&HasApp(previous))

            throw new IOException("已检测到旧版，请选择该程序目录进行覆盖。\n"+previous);

        upgraded=ValidateTarget(dir);
        CheckStopped(dir);
        WebView2Prerequisite.Ensure(status);
        status("\u6b63\u5728\u6821\u9a8c\u5e76\u5b89\u88c5\u963f\u865e\u684c\u9762\u6587\u4ef6\u2026");

        string backup=null;

        if(upgraded){

            backup=UpdateFiles(dir,progress,()=>RegisterInstall(dir,desktop,previous));

            foreach(string link in Links(true))
                try{Shortcut(Path.Combine(Path.GetDirectoryName(link),"轻屿桌面.lnk"),dir,true);}catch{}

        }else{

            bool directoryExisted=Directory.Exists(dir);

            Extract(dir,p=>progress(p*95/100));

            try{RegisterInstall(dir,desktop,previous);}



            catch{



                try{RemoveFreshPayload(dir,directoryExisted);}catch{}

                throw;

            }

            progress(100);

        }

        return backup;

    }

    sealed class SetupForm : Form {

        string installedPath;

        TextBox destination;

        CheckBox desktop;

        Button start, browse;

        Label status;

        ProgressBar progress;

        bool running=false,installed=false,desktopChosen=false,settingDesktopDefault=false;

        readonly Color ink=Color.FromArgb(27,46,66), muted=Color.FromArgb(71,96,115), blue=Color.FromArgb(25,101,139);

        Label TextAt(string text,int x,int y,int width,int height,float size,Color color,bool bold=false){

            var l=new Label{Text=text,Location=new Point(x,y),Size=new Size(width,height),Font=new Font("Microsoft YaHei UI",size,bold?FontStyle.Bold:FontStyle.Regular),ForeColor=color,TextAlign=ContentAlignment.MiddleLeft};

            Controls.Add(l);return l;

        }

        Button MakeButton(string text,int x,int y,int w,int h,bool accent){

            var b=new Button{Text=text,Location=new Point(x,y),Size=new Size(w,h),Cursor=Cursors.Hand,FlatStyle=FlatStyle.Flat,BackColor=accent?blue:Color.FromArgb(230,239,246),ForeColor=accent?Color.White:ink};

            b.FlatAppearance.BorderSize=0;Controls.Add(b);return b;

        }

        public SetupForm(){

            SuspendLayout();

            Text=NameForSetup();Font=new Font("Microsoft YaHei UI",10);ForeColor=ink;Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);

            StartPosition=FormStartPosition.CenterScreen;FormBorderStyle=FormBorderStyle.FixedDialog;MaximizeBox=false;BackColor=Color.White;

            AutoScaleDimensions=new SizeF(96,96);AutoScaleMode=AutoScaleMode.Dpi;ClientSize=new Size(540,378);

            TextAt("阿虞桌面",28,20,280,44,21,ink,true);

            TextAt("1.0.2  ·  安装和更新",315,30,200,28,10,blue,true);

            TextAt("Windows 10 / 11 x64 \u00b7 \u7f3a\u5c11\u65f6\u81ea\u52a8\u5b89\u88c5\u5fae\u8f6f WebView2",30,72,490,29,10,muted);

            TextAt("安装位置",30,119,220,26,10,ink,true);

            destination=new TextBox{Location=new Point(32,152),Width=386,Text=DefaultFolder()};Controls.Add(destination);

            browse=MakeButton("浏览…",430,149,79,32,false);

            browse.Click+=(o,e)=>{
                using(var f=new FolderBrowserDialog{Description="请选择安装位置。首次安装会自动创建阿虞桌面文件夹，旧版目录保持不变。"}){
                    if(f.ShowDialog(this)==DialogResult.OK) {
                        try{destination.Text=ResolveInstallTarget(f.SelectedPath,true);}
                        catch(Exception ex){MessageBox.Show(this,ex.Message,Text,MessageBoxButtons.OK,MessageBoxIcon.Warning);}
                    }
                }
            };

            desktop=new CheckBox{Text="创建桌面快捷方式",Location=new Point(31,198),Width=240,Height=27};Controls.Add(desktop);

            desktop.CheckedChanged+=(o,e)=>{if(!settingDesktopDefault)desktopChosen=true;};

            status=TextAt("",30,231,483,47,9.5f,muted);

            progress=new ProgressBar{Location=new Point(32,287),Size=new Size(477,5),Style=ProgressBarStyle.Continuous};Controls.Add(progress);

            TextAt("开源许可  AGPL-3.0",30,314,220,38,9,muted);

            start=MakeButton("开始安装",365,309,144,44,true);start.Click+=DoInstall;AcceptButton=start;

            destination.TextChanged+=(o,e)=>UpdateMode();

            UpdateMode();

            FormClosing+=(o,e)=>{e.Cancel=running;}; ResumeLayout(true);

        }

static string NameForSetup(){return "阿虞桌面 · 安装程序";}

        void UpdateMode(){

            if(running||installed)return;

            string resolved=null;
            string pathError=null;
            try{resolved=ResolveInstallTarget(destination.Text,false);}
            catch(ArgumentException ex){pathError=ex.Message;}
            catch(IOException ex){pathError=ex.Message;}
            catch(UnauthorizedAccessException ex){pathError=ex.Message;}
            bool upgrade=resolved!=null&&LooksLikeUpgrade(resolved);

            start.Text=upgrade?"更新当前安装":"开始安装";

            if(!desktopChosen){

                settingDesktopDefault=true;

                desktop.Checked=!upgrade;

                settingDesktopDefault=false;

            }

            status.Text=resolved==null?(pathError??"请选择安装位置。"):
                !Same(resolved,destination.Text.Trim().TrimEnd('\\'))?"实际安装位置："+resolved:
                upgrade?"请先退出旧版再覆盖升级。安装程序会备份旧程序和现有设置，不会移动桌面文件。":
                "全新安装到所示文件夹。默认创建桌面快捷方式，不会修改原有个人文件。";

        }

        void DoInstall(object sender,EventArgs args){

            if(running)return;

            if(installed){

                try{Process.Start(new ProcessStartInfo(Below(installedPath,Exe)){WorkingDirectory=installedPath,UseShellExecute=false});Close();}

                catch(Exception ex){MessageBox.Show(this,ex.Message,Text,MessageBoxButtons.OK,MessageBoxIcon.Warning);}

                return;

            }

            // Show the exact destination before the install code uses it.
            // Install independently revalidates the final destination.
            try{destination.Text=ResolveInstallTarget(destination.Text,false);}
            catch(Exception ex){MessageBox.Show(this,ex.Message,Text,MessageBoxButtons.OK,MessageBoxIcon.Warning);return;}

            running=true;start.Enabled=browse.Enabled=desktop.Enabled=destination.Enabled=false;

            status.Text="正在准备并校验程序文件…";start.Text="安装中";

            try{

                installedPath=NormalizeTarget(destination.Text);

                bool upgraded;

                string backup=Install(installedPath,desktop.Checked,i=>{progress.Value=i;Application.DoEvents();},text=>{status.Text=text;status.Refresh();},out upgraded);

                installed=true;start.Text="启动阿虞桌面";

                status.Text=upgraded && BackupCleanupIncomplete?"升级完成。部分旧备份无法安全清理，已保留。":upgraded && Directory.Exists(backup)?"升级完成。备份保存在安装目录内的 "+Path.GetFileName(backup)+"。":"安装完成。可直接启动或使用开始菜单中的阿虞桌面。";

            }catch(Exception ex){

                MessageBox.Show(this,ex.Message,Text,MessageBoxButtons.OK,MessageBoxIcon.Warning);

                progress.Value=0;start.Text="重新安装";browse.Enabled=desktop.Enabled=destination.Enabled=true;status.Text="未完成安装，请按错误提示检查安装位置或文件占用。";

            }finally{running=false;start.Enabled=true;}

        }

    }

#endif

    [STAThread] public static int Main(string[] args){

        try{

#if UNINSTALL

            if(args.Length>0&&(args[0]=="--rollback"||args[0]=="--rollback-run"))return Rollback(args);
            return Remove(args);

#else

            if(args.Length==2&&args[0]=="--extract-only"){Extract(args[1],i=>{});return 0;}

            if(args.Length>0)return 2;

            SetProcessDPIAware(); Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);

            Application.Run(new SetupForm());return 0;

#endif

        }catch(Exception e){

            if(args.Length==0

#if UNINSTALL

            ||args[0]=="--remove"||args[0]=="--rollback"||args[0]=="--rollback-run"

#endif

            )MessageBox.Show(e.Message,Name,MessageBoxButtons.OK,MessageBoxIcon.Error);

            else Console.Error.WriteLine(e.ToString());

            return 1;

        }

    }

}

