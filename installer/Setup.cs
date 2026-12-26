using System;
using System.IO;
using System.Text;
using System.Drawing;
using System.Reflection;
using System.IO.Compression;
using System.Diagnostics;
using System.Windows.Forms;
using System.Threading.Tasks;

class Setup : Form {
    TextBox[] field = new TextBox[4];
    TextBox log = new TextBox();
    Button install = new Button();
    bool busy;
    CheckBox portable=new CheckBox(), shortcut=new CheckBox(), desktop=new CheckBox();
    string StandardFolder { get{return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"CBR2-World");} }
    string PortableFolder { get{return Path.Combine(AppDomain.CurrentDomain.BaseDirectory,"CBR2-World");} }
    void CreateShortcuts(string folder){
        if(portable.Checked)return;
        if(shortcut.Checked)TryShortcut(folder,Environment.SpecialFolder.Programs,"Start menu");
        if(desktop.Checked)TryShortcut(folder,Environment.SpecialFolder.DesktopDirectory,"Desktop");
    }
    void TryShortcut(string folder,Environment.SpecialFolder location,string label){
        try {
            AddShortcut(folder,Environment.GetFolderPath(location));
            log.AppendText(label+" shortcut created."+Environment.NewLine);
        } catch(Exception e){
            log.AppendText(label+" shortcut skipped. "+e.Message+Environment.NewLine);
        }
    }
    static void AddShortcut(string folder,string destination){
        if(String.IsNullOrEmpty(destination)||!Directory.Exists(destination))throw new IOException("Shortcut folder unavailable.");
        string path=Path.Combine(destination,"Cobra The Arcade RC9.lnk");
        if(File.Exists(path))throw new IOException("An existing shortcut was kept.");
        Type type=Type.GetTypeFromProgID("WScript.Shell",true);
        object shell=Activator.CreateInstance(type);
        object link=type.InvokeMember("CreateShortcut",BindingFlags.InvokeMethod,null,shell,new object[]{path});
        link.GetType().InvokeMember("TargetPath",BindingFlags.SetProperty,null,link,new object[]{Path.Combine(folder,"CobraLauncher.exe")});
        link.GetType().InvokeMember("WorkingDirectory",BindingFlags.SetProperty,null,link,new object[]{folder});
        link.GetType().InvokeMember("Save",BindingFlags.InvokeMethod,null,link,null);
    }
    static int Run(string args,Action<string> report) {
        string dir=Path.Combine(Path.GetTempPath(),"CBR-"+Guid.NewGuid().ToString("N"));
        if(Directory.Exists(dir))throw new IOException("Temporary folder already exists.");
        Directory.CreateDirectory(dir);
        try {
            report("Unpacking offline tools...");
            using(var data=Assembly.GetExecutingAssembly().GetManifestResourceStream("rc"))
            using(var archive=new ZipArchive(data,ZipArchiveMode.Read)) {
                foreach(var e in archive.Entries) {
                    var path=Path.GetFullPath(Path.Combine(dir,e.FullName));
                    if(!path.StartsWith(dir+"\\",StringComparison.OrdinalIgnoreCase))throw new InvalidDataException();
                    Directory.CreateDirectory(Path.GetDirectoryName(path));
                    e.ExtractToFile(path);
                }
            }
            var info=new ProcessStartInfo(Path.Combine(dir,@"python\python.exe"),"-I -B -X utf8 -u "+args);
            info.WorkingDirectory=dir;
            info.CreateNoWindow=true;
            info.UseShellExecute=false;
            info.RedirectStandardOutput=true;
            info.StandardOutputEncoding=Encoding.UTF8;
            using(var p=Process.Start(info)){
                string line;
                while((line=p.StandardOutput.ReadLine())!=null)report(line);
                p.WaitForExit();
                return p.ExitCode;
            }
        } finally {Directory.Delete(dir,true);}
    }
    static string Quote(string s){
        if(String.IsNullOrWhiteSpace(s)||s.IndexOfAny(new[]{'"','\r','\n'})>=0)throw new IOException("Use a path without quotation marks.");
        var path=Path.GetFullPath(s.Trim());
        return "\""+path+(path.EndsWith("\\")?"\\":"")+"\"";
    }
    const string CardExample="NM00021 CBR2, Ver.B a026081331195a.bin.gz";
    const string DiskExample="NM00021 CBR1-HA (HDD).img.gz";
    const string CardHelp="Select a CBR2 World Ver. B program card or its folder.\r\nExamples: NM00021.ps2 or "+CardExample+"\r\nNo repacking required. Player saves and .acgame files are not program cards.";
    static bool CardName(string path){
        string name=Path.GetFileName(path).ToLowerInvariant();
        return name.EndsWith(".ps2") || name.EndsWith(".bin") || name.EndsWith(".ps2.gz") || name.EndsWith(".bin.gz");
    }
    static string CardFile(string input){
        if(File.Exists(input)){
            if(!CardName(input))throw new IOException(CardHelp);
            return Path.GetFullPath(input);
        }
        if(!Directory.Exists(input))throw new IOException(CardHelp);
        string card=null;
        foreach(string path in Directory.EnumerateFiles(input)){
            string name=Path.GetFileName(path).ToLowerInvariant();
            if(!CardName(path) || name.Contains("cbr1"))continue;
            if(name.EndsWith(".bin") && new FileInfo(path).Length!=8650752)continue;
            if(card!=null)throw new IOException("Multiple program cards found. Click File to choose your CBR2 World Ver. B card.");
            card=path;
        }
        if(card==null)throw new IOException("No supported program card found. "+CardHelp);
        return Path.GetFullPath(card);
    }
    const string BiosHelp="Select your uncompressed 2 MiB System 256 BIOS file (r27v1602f.8g).";
    const string DiskHelp="Select the CBR1-HA hard disk file, either "+DiskExample+" or a standalone CBR1-HA CHD v5 (40.06 or 41.11 GB) such as cbr1-ha.chd.";
    const string OutputHelp="Enter a new installation folder under an existing directory. Setup creates the final folder for you.";
    string RequiredPath(int i,string help){
        var value=field[i].Text.Trim();
        if(value.Length==0 || value.IndexOfAny(new[]{'"','\r','\n'})>=0){
            field[i].Focus();
            throw new IOException(help+(value.Contains("\"")?" Remove the quotation marks.":""));
        }
        return Path.GetFullPath(value);
    }
    string scannedFolder;
    readonly bool[] automatic=new bool[3];
    void FillDetected(int i,string value){
        if(!automatic[i] && !String.IsNullOrWhiteSpace(field[i].Text))return;
        field[i].Text=value ?? "";
        automatic[i]=value!=null;
    }
    void DetectFiles(bool refresh){
        string input=field[0].Text.Trim();
        if(busy || (!refresh && input==scannedFolder))return;
        scannedFolder=input;
        FillDetected(1,null);
        FillDetected(2,null);
        try{
            string folder=input;
            if(File.Exists(input))
                folder=Path.GetDirectoryName(Path.GetFullPath(input));
            if(!Directory.Exists(folder)){log.Text=CardHelp;return;}
            string bios=Path.Combine(folder,"r27v1602f.8g");
            if(File.Exists(bios))FillDetected(1,bios);
            string disk=null;
            bool multiple=false;
            foreach(string path in Directory.EnumerateFiles(folder)){
                if(!path.EndsWith(".chd",StringComparison.OrdinalIgnoreCase) &&
                   !path.EndsWith(".img.gz",StringComparison.OrdinalIgnoreCase))continue;
                if(disk!=null){multiple=true;break;}
                disk=path;
            }
            if(!multiple)FillDetected(2,disk);
            string message;
            try{message="Program card: "+Path.GetFileName(CardFile(input));}
            catch(IOException e){log.Text=e.Message;return;}
            message+="\r\nBIOS: "+(automatic[1]?"Found r27v1602f.8g.":String.IsNullOrWhiteSpace(field[1].Text)?"Select r27v1602f.8g using Browse.":"Kept your selection.");
            message+="\r\nDisk: "+(automatic[2]?"Found "+Path.GetFileName(disk):!String.IsNullOrWhiteSpace(field[2].Text)?"Kept your selection.":multiple?"Multiple images found. Select the matching disk using Browse.":"Select a .chd or .img.gz file using Browse.");
            log.Text=message;
        }catch(Exception e){
            log.Text="Could not scan this folder. "+e.Message;
        }
    }
    string InstallArguments(){
        DetectFiles(false);
        string card=CardFile(RequiredPath(0,CardHelp));
        string bios=RequiredPath(1,BiosHelp);
        if(!File.Exists(bios) || new FileInfo(bios).Length!=2097152)throw new IOException(BiosHelp);
        string disk=RequiredPath(2,DiskHelp);
        bool chd=disk.EndsWith(".chd",StringComparison.OrdinalIgnoreCase);
        if(!File.Exists(disk) || (!chd && !disk.EndsWith(".img.gz",StringComparison.OrdinalIgnoreCase)))throw new IOException(DiskHelp);
        string output=RequiredPath(3,OutputHelp);
        if(Directory.Exists(output)||File.Exists(output)||!Directory.Exists(Path.GetDirectoryName(output)))throw new IOException(OutputHelp);
        return "install.py --dump "+Quote(card)+" --bios "+Quote(bios)+" --output "+Quote(output)+(chd?" --chd ":" --raw ")+Quote(disk)+(portable.Checked?" --portable":"");
    }
    void BrowseCard(){
        using(var d=new OpenFileDialog()){
            d.Title="Choose your CBR2 World Ver. B program card";
            d.Filter="Program card|*.ps2;*.bin;*.bin.gz;*.ps2.gz|All files|*.*";
            if(d.ShowDialog(this)==DialogResult.OK){field[0].Text=d.FileName;DetectFiles(true);}
        }
    }
    void Browse(int i){
        if(i==0||i==3){
            using(var d=new FolderBrowserDialog()){
                d.Description=i==0?"Choose the folder containing NM00021.ps2 or "+CardExample:"Select a parent folder. Setup will add CBR2-World.";
                if(d.ShowDialog(this)==DialogResult.OK){
                    field[i].Text=i==0?d.SelectedPath:Path.Combine(d.SelectedPath,"CBR2-World");
                    if(i==0)DetectFiles(true);
                }
            }
        }else using(var d=new OpenFileDialog()){
            d.Filter=i==1?"System 256 BIOS|r27v1602f.8g|All files|*.*":"CBR1-HA hard disk|*.chd;*.img.gz|CBR1-HA CHD v5|*.chd|Compressed raw disk|*.img.gz";
            if(d.ShowDialog(this)==DialogResult.OK){field[i].Text=d.FileName;automatic[i]=false;}
        }
    }
    void Add(Control c,int x,int y,int w,int h,string text){
        c.SetBounds(x,y,w,h);c.Text=text;Controls.Add(c);
        if(c is Button){var b=(Button)c;b.FlatStyle=FlatStyle.Flat;b.BackColor=Color.FromArgb(32,57,89);b.FlatAppearance.BorderSize=0;}
        if(c is TextBox){c.BackColor=Color.FromArgb(23,36,57);c.ForeColor=Color.White;}
    }
    Setup(){
        Text="Cobra The Arcade    /    Windows Setup";
        Icon=Icon.ExtractAssociatedIcon(Application.ExecutablePath);
        Font=new Font("Segoe UI",10);AutoScaleMode=AutoScaleMode.Dpi;
        ClientSize=new Size(694,687);FormBorderStyle=FormBorderStyle.FixedSingle;
        StartPosition=FormStartPosition.CenterScreen;MaximizeBox=false;
        BackColor=Color.FromArgb(10,18,33);ForeColor=Color.White;
        Color gold=Color.FromArgb(255,195,66);
        Add(new Label{Font=new Font("Segoe UI",18,FontStyle.Bold),ForeColor=gold},24,17,650,40,"COBRA THE ARCADE    /    RC9");
        Add(new Label(),26,62,650,26,"World Ver. B    •    Select a card file or folder to find the BIOS and disk nearby.");
        string[] labels={"1. Program card   •   CBR2 World Ver. B (.ps2, .bin, .ps2.gz or .bin.gz)","2. System 256 BIOS file   •   r27v1602f.8g (2 MiB, uncompressed)","3. Hard disk file   •   "+DiskExample+" or cbr1-ha.chd","4. New installation folder   •   Setup creates this folder"};
        for(int i=0;i<4;i++){
            int y=100+68*i,j=i;
            Add(new Label(),26,y,640,23,labels[i]);
            Add(field[i]=new TextBox(),28,y+25,i==0?440:534,28,i==3?Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"CBR2-World"):"");
            if(i==0){
                Button file=new Button();Add(file,478,y+23,84,30,"File");
                file.Click+=delegate{BrowseCard();};
            }
            Button b=new Button();Add(b,572,y+23,94,30,i==0?"Folder":"Browse");b.Click+=delegate{Browse(j);};
        }
        field[0].Leave+=delegate{DetectFiles(false);};
        field[1].TextChanged+=delegate{automatic[1]=false;};
        field[2].TextChanged+=delegate{automatic[2]=false;};
        Add(portable,28,372,278,28,"Portable installation");
        Add(shortcut,28,402,310,28,"Create a Start menu shortcut");
        Add(desktop,350,402,316,28,"Create a desktop shortcut");
        var modeHint=new Label{ForeColor=Color.LightSteelBlue};
        Add(modeHint,28,436,640,48,"Standard defaults to your local app folder. Cards, cache and settings stay in the game folder.");
        bool rememberMenu=shortcut.Checked,rememberDesktop=desktop.Checked;
        portable.CheckedChanged+=delegate{
            if(field[3].Text==StandardFolder || field[3].Text==PortableFolder)
                field[3].Text=portable.Checked?PortableFolder:StandardFolder;
            if(portable.Checked){
                rememberMenu=shortcut.Checked;
                rememberDesktop=desktop.Checked;
                shortcut.Checked=desktop.Checked=false;
            }else{
                shortcut.Checked=rememberMenu;
                desktop.Checked=rememberDesktop;
            }
            shortcut.Enabled=desktop.Enabled=!portable.Checked;
            modeHint.Text=portable.Checked?"Choose a writable folder on your drive. No shortcuts. To move the game, close it and copy the whole folder.":"Standard defaults to your local app folder. Cards, cache and settings stay in the game folder.";
        };
        log.Multiline=true;log.ReadOnly=true;log.ScrollBars=ScrollBars.Vertical;
        Add(log,28,489,638,108,CardHelp);
        Add(install,490,615,176,46,"Install");install.BackColor=gold;install.ForeColor=BackColor;
        Add(new Label(),26,627,450,28,"Your original dumps will stay in place.");
        FormClosing+=delegate(object o,FormClosingEventArgs e){if(busy && e.CloseReason==CloseReason.UserClosing)e.Cancel=true;};
        install.Click+=async delegate {
            try {
                if(install.Text=="Done"){Close();return;}
                string args=InstallArguments();
                busy=true;log.Clear();
                foreach(Control c in Controls)if(c!=log)c.Enabled=false;
                install.Text="Installing...";
                int rc=await Task.Run(()=>Run(args,s=>BeginInvoke(new Action(()=>log.AppendText(s+Environment.NewLine)))));
                if(rc==0){
                    CreateShortcuts(Path.GetFullPath(field[3].Text.Trim()));
                    log.AppendText("Game folder  "+field[3].Text+Environment.NewLine);
                    busy=false;install.Text="Done";install.Enabled=true;return;}
                log.AppendText("Installation stopped. Check INSTALL.md before retrying.\r\n");
            }catch(Exception e){if(!busy)log.Clear();log.AppendText(e.Message+Environment.NewLine);}
            busy=false;foreach(Control c in Controls)c.Enabled=true;shortcut.Enabled=desktop.Enabled=!portable.Checked;install.Text="Install";
        };
    }
    [STAThread] static int Main(string[] args){
        if(args.Length>0){
            if(args.Length!=1||args[0]!="--verify-package")return 2;
            try{return Run("-c \"import runpy;from pathlib import Path;p=runpy.run_path('install.py');p['verify'](Path('app'));p['converter']();runpy.run_path('prepare.py');runpy.run_path('guest-tools/build_guests.py')['tools'](Path('tools/ps2_recomp.exe'),Path('tools/llvm-mingw'))\"",s=>{});}
            catch{return 3;}
        }
        Application.EnableVisualStyles();Application.Run(new Setup());return 0;
    }
}
