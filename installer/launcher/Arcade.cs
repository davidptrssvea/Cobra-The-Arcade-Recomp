using System;
using System.IO;
using System.Linq;
using System.Text;
using System.Collections.Generic;
using System.Diagnostics;
using System.Runtime.InteropServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Media;
using Microsoft.Win32;

namespace CbrLauncher {
sealed partial class Storage {
    string ArcadeFile {get{return Path.Combine(Root,"cabinet.ini");}}
    public string Option(string k,string fallback){
        string v;return Read(ArcadeFile).TryGetValue(k,out v)?v:fallback;
    }
    public void ArcadeSave(Dictionary<string,string> values){Change(ArcadeFile,values);}
    // Store WPF names in cabinet.ini and pass only validated Windows virtual keys.
    public static readonly string[] PedalKeys=new[]{"Default","Space","LeftShift","RightShift","LeftCtrl"}
        .Concat(Enumerable.Range('A',26).Select(n=>((char)n).ToString()))
        .Concat(new[]{"D0","D1","D2","D3","D4","D7","D9"})
        .Concat(Enumerable.Range(0,10).Select(n=>"NumPad"+n)).ToArray();
    public string PairPedal(int seat){
        string key=Option("pedal"+seat,"Default");
        return PedalKeys.Contains(key)?key:"Default";
    }
    public static void CheckPedals(string first,string second){
        if(first!="Default" && (first==second || (second=="Default" && (first=="Space" || first=="RightShift"))))
            throw new IOException("Choose different pedal keys. P2 Default uses Space and Right Shift with mouse and keyboard.");
    }
    public bool Direct {get{return Option("direct","0")=="1";}}
    public void Configure(ProcessStartInfo start){
        var e=start.EnvironmentVariables;
        for(int p=1;p<=2;p++){
            var model=Option("model"+p,"Default");
            if(model=="Default")continue;
            e["CBR_GUN"+p]="1";
            e["CBR_DEV"+p]=Option("device"+p,"0");
            e["CBR_X"+p]=Option("x"+p,"0");e["CBR_Y"+p]=Option("y"+p,"0");
            e["CBR_FRAME"+p]=Option("frame"+p,model=="Sinden"?"100":"0");
        }
        if(Direct){e["CBR_CABINET"]="1";e["CBR_QUIT_KEY"]=Option("exit","27");}
    }
    public void ExportHistory(string path){
        if(Selected==0 || Inspect(Selected)==null)throw new IOException("Select a saved card first.");
        var copies=Copies(Selected);
        if(copies.Length>5000)throw new IOException("Too many versions for one archive.");
        using(var m=new MemoryStream()){
            using(var w=new BinaryWriter(m,Utf8,true)){
                w.Write(0x32434243);w.Write(Names[Selected]);w.Write(copies.Length+1);
                foreach(var f in new[]{FileFor(Selected)}.Concat(copies)){
                    var b=CardCopy(f);
                    if(Decode(b)==null)throw new IOException("Invalid card version. No files were exported.");
                    w.Write(File.GetLastWriteTimeUtc(f).Ticks);w.Write(b);
                }
            }
            Atomic(path,m.ToArray(),false);
        }
    }
    public int ImportHistory(string path){
        string label;var tracks=new List<byte[]>();var dates=new List<DateTime>();
        using(var f=File.OpenRead(path)){
            if(f.Length>500000)throw new InvalidDataException("Archive exceeds the card limit.");
            using(var b=new BinaryReader(f,Utf8)){
                if(b.ReadInt32()!=0x32434243)throw new InvalidDataException("Not a CBR2 archive.");
                label=Name(b.ReadString());
                int count=b.ReadInt32();
                if(count<1||count>5001||f.Length-f.Position!=count*(8+Bytes))throw new InvalidDataException("Invalid archive length.");
                for(int i=0;i<count;i++){
                    var date=new DateTime(b.ReadInt64(),DateTimeKind.Utc);
                    if(date.Year<1980)throw new InvalidDataException("Invalid card date.");
                    dates.Add(date);
                    var v=b.ReadBytes(Bytes);
                    if(v.Length!=Bytes||Decode(v)==null)throw new InvalidDataException("A card checksum failed.");
                    tracks.Add(v);
                }
            }
        }
        EnsureCards();
        int id=Enumerable.Range(1,Slots).FirstOrDefault(i=>!Names.ContainsKey(i)&&State(i)==CardState.New&&!File.Exists(FileFor(i)+".bak"));
        if(id==0)throw new IOException("All card slots are in use.");
        Directory.CreateDirectory(BackupFolder);Check(BackupFolder);
        var created=new List<string>();
        try{
            for(int i=0;i<tracks.Count;i++){
                string file=i==0?FileFor(id):Path.Combine(BackupFolder,Key(id)+"-import-"+Guid.NewGuid().ToString("N")+".cbr");
                Atomic(file,tracks[i],false);created.Add(file);
                File.SetLastWriteTimeUtc(file,dates[i]);
            }
            Change(Index,new Dictionary<string,string>{{Key(id),label},{"active",id.ToString()}});
        }catch{foreach(var file in created)File.Delete(file);throw;}
        Reload();return tracks.Count;
    }
}

static class Arcade {
    [StructLayout(LayoutKind.Sequential)] struct Raw {public IntPtr device;public uint kind;}
    [DllImport("user32.dll")] static extern uint GetRawInputDeviceList([Out] Raw[] list,ref uint count,uint size);
    [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern uint GetRawInputDeviceInfoW(IntPtr handle,uint command,StringBuilder name,ref uint size);
    static Dictionary<string,string> Devices(){
        var result=new Dictionary<string,string>{{"0","Automatic · first available"}};
        uint size=(uint)Marshal.SizeOf(typeof(Raw)),n=0;
        GetRawInputDeviceList(null,ref n,size);
        if(n==0||n>1024)return result;
        var list=new Raw[n];
        uint used=GetRawInputDeviceList(list,ref n,size);
        if(used>list.Length)return result;
        for(int i=0;i<used;i++){
            if(list[i].kind!=0)continue;
            uint len=1024;var s=new StringBuilder(1024);
            if(GetRawInputDeviceInfoW(list[i].device,0x20000007,s,ref len)==uint.MaxValue||s.Length==0)continue;
            uint h=2166136261;
            foreach(char c in s.ToString())h=unchecked((h^c)*16777619u);
            string[] parts=s.ToString().Split('#');
            string label=parts.Length>1?parts[1]:"Pointer";
            result[h.ToString()]=label.Substring(0,Math.Min(22,label.Length))+" · "+h.ToString("X8");
        }
        return result;
    }
    public static void Preset(string[] v,int n){
        if(n==0)return;
        v[0]=new[]{"","720p","1080p","4k"}[n];
        v[1]=n==3?"6":"0";v[2]=n==1?"0":"1";v[3]=n==1?"0":n==2?"4":"16";
        v[4]="1";v[7]=n==1?"0":"1";v[10]="60";v[11]="1";
    }
    public static bool AutoRun(Storage store){
        if((!store.Direct && Environment.GetEnvironmentVariable("SVEA_LAUNCH_MODE")!="direct") || (Keyboard.Modifiers&ModifierKeys.Shift)!=0)return false;
        var app=Application.Current;
        var old=app.ShutdownMode;
        app.ShutdownMode=ShutdownMode.OnExplicitShutdown;
        var curtain=new Window{WindowStyle=WindowStyle.None,ResizeMode=ResizeMode.NoResize,WindowState=WindowState.Maximized,
            Background=Brushes.Black,ShowInTaskbar=false,Cursor=Cursors.None,Title="Cobra The Arcade"};
        try{
            curtain.Show();
            var loop=new System.Windows.Threading.DispatcherFrame();
            using(var game=new Process{StartInfo=store.Command(),EnableRaisingEvents=true}){
                game.Exited+=delegate{curtain.Dispatcher.BeginInvoke(new Action(()=>loop.Continue=false));};
                if(!game.Start())return false;
                System.Windows.Threading.Dispatcher.PushFrame(loop);
                return game.ExitCode==0;
            }
        }finally{curtain.Close();app.ShutdownMode=old;}

    }
    static bool testing;
    public static void Open(Window owner,Storage store,string[] settings){
        var dialog=new Window{Owner=owner,Title="Cobra  /  Arcade settings",Width=792,Height=Math.Min(735,SystemParameters.WorkArea.Height-20),
            WindowStartupLocation=WindowStartupLocation.CenterOwner,Background=UI.Color("#0D1627"),FontFamily=new FontFamily("Segoe UI"),FontSize=15};
        var content=new StackPanel{Margin=new Thickness(25,15,25,22)};
        dialog.Content=new ScrollViewer{Content=content,VerticalScrollBarVisibility=ScrollBarVisibility.Auto};
        Action<string,bool> label=(s,title)=>content.Children.Add(new TextBlock{Text=s,Foreground=UI.Color(title?"#FFCA55":"#DCE7FA"),
            FontSize=title?19:14,FontWeight=title?FontWeights.SemiBold:FontWeights.Normal,TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,title?13:4,0,6)});
        Func<StackPanel> row=()=>{var p=new StackPanel{Orientation=Orientation.Horizontal};content.Children.Add(p);return p;};
        Func<StackPanel,string[],string,int,ComboBox> combo=(p,items,current,width)=>{
            var c=new ComboBox{Width=width,ItemsSource=items,SelectedIndex=Math.Max(0,Array.IndexOf(items,current)),Margin=new Thickness(0,3,9,3),Padding=new Thickness(6)};
            p.Children.Add(c);return c;};
        Func<StackPanel,string,Action,Button> button=(p,name,run)=>{
            var btn=new Button{Content=name,Padding=new Thickness(13,7,13,7),Margin=new Thickness(0,5,10,2)};
            btn.Click+=(sender,e)=>{try{run();}catch(Exception ex){MessageBox.Show(dialog,ex.Message,"Cobra",MessageBoxButton.OK,MessageBoxImage.Warning);}};
            p.Children.Add(btn);return btn;};
        label("Graphics presets",true);
        var preset=combo(row(),new[]{"Keep current settings","Light  /  720p · 60 FPS · effects off","Balanced  /  1080p · 60 FPS · FXAA · HD HUD","High  /  4K · 60 FPS · FXAA · CRT DX · HD HUD"},"",560);
        label("Presets enable Low Latency and VSync. Adjust the frame cap separately in Settings.",false);
        label("Light guns   /   Raw Input",true);
        label("Use absolute mouse mode. Trigger = left button, pedal = right button. Bind each gun by USB ID. For two players choose Two light guns or Two Sindens at launch.",false);
        var devices=Devices();var changes=new Dictionary<string,string>();
        var readers=new List<Action>();
        for(int i=1;i<=2;i++){
            int seat=i;
            string saved=store.Option("device"+seat,"0");
            if(!devices.ContainsKey(saved))devices[saved]="Offline · "+saved;
            var ids=devices.Keys.ToArray();
            label("P"+seat+"       Profile                          Device                                             Border                 X / Y trim (px)",false);
            var p=row();
            var gun=combo(p,new[]{"Default","Sinden","Gun4IR","AimTrak","Retro Shooter","OpenFIRE"},store.Option("model"+seat,"Default"),142);
            var device=combo(p,devices.Values.ToArray(),devices[saved],263);
            var frames=new[]{"0","100","150"};
            var border=combo(p,new[]{"Off","100%","150%"},"",95);
            border.SelectedIndex=Math.Max(0,Array.IndexOf(frames,store.Option("frame"+seat,"0")));
            gun.SelectionChanged+=(sender,e)=>border.SelectedIndex=gun.SelectedIndex==1?1:0;
            var offsets=new List<TextBox>();
            foreach(string k in new[]{"x","y"}){
                var text=new TextBox{Width=63,Text=store.Option(k+seat,"0"),Margin=new Thickness(0,3,9,3),Padding=new Thickness(5)};
                offsets.Add(text);p.Children.Add(text);
            }
            readers.Add(()=>{
                changes["model"+seat]=(string)gun.SelectedItem;
                changes["device"+seat]=ids[device.SelectedIndex];
                changes["frame"+seat]=frames[border.SelectedIndex];
                for(int axis=0;axis<2;axis++){
                    int v;if(!int.TryParse(offsets[axis].Text,out v)||v< -300||v>300)throw new IOException("Use offsets from -300 to 300 pixels.");
                    changes[(axis==0?"x":"y")+seat]=v.ToString();
                }
            });
        }
        label("Default uses your existing controls. A bound gun reconnects on the same USB path. Positive offsets move right or down.",false);
        label("Local co-op pedals",true);
        label("Choose a keyboard pedal for each player. Mouse and controller pedals still work. With mouse and keyboard, a P2 key replaces Right Shift and Space. Esc pauses both players.",false);
        var pedals=row();
        var choices=new List<ComboBox>();
        for(int i=1;i<=2;i++){
            pedals.Children.Add(new TextBlock{Text="P"+i,Foreground=UI.Color("#DCE7FA"),Margin=new Thickness(0,10,10,0)});
            choices.Add(combo(pedals,Storage.PedalKeys,store.PairPedal(i),180));
        }
        readers.Add(()=>{
            string first=(string)choices[0].SelectedItem,second=(string)choices[1].SelectedItem;
            Storage.CheckPedals(first,second);
            changes["pedal1"]=first;changes["pedal2"]=second;
        });
        var tests=row();
        for(int i=1;i<=2;i++){
            int player=i;
            button(tests,"Test P"+player+" recoil",()=>{
                if(testing)return;
                if(!store.OutputsEnabled)throw new IOException("Enable MAME / HOTR in Settings first.");
                if(MessageBox.Show(dialog,"This sends one live 35 ms P"+player+" recoil pulse. Check that the selected device is ready. Continue?","cobrata",MessageBoxButton.YesNo,MessageBoxImage.Warning,MessageBoxResult.No)!=MessageBoxResult.Yes)return;
                var start=store.Command(true);start.EnvironmentVariables["CBR_SINGLE_PULSE"]="P"+player;
                testing=true;
                try{using(var child=Process.Start(start)){
                    child.WaitForExit();
                    if(child.ExitCode!=0)throw new IOException("Output test failed. Close other game sessions and retry.");
                    MessageBox.Show(dialog,"P"+player+" pulse generated. Confirm the result in your recoil application.","cobrata");
                }}finally{testing=false;}
            });
        }
        label("Cabinet mode",true);
        var cabinet=row();
        var direct=combo(cabinet,new[]{"Show launcher","Start game directly · borderless"},store.Direct?"Start game directly · borderless":"",322);
        int[] keys={27,119,120,121,122,123,35};
        var exit=combo(cabinet,new[]{"Exit · Esc","Exit · F8","Exit · F9","Exit · F10","Exit · F11","Exit · F12","Exit · End"},"",158);
        exit.SelectedIndex=Math.Max(0,Array.IndexOf(keys.Select(k=>k.ToString()).ToArray(),store.Option("exit","27")));
        label("Hold Shift while opening the launcher to bypass direct start. The exit key replaces its normal action. Use a key that is free on your cabinet.",false);
        label("Portable mode   /   Always on",true);
        label("Close the game and move the entire folder to another writable location. Rebind USB devices on a new PC. Card archives include unlocks and history. Import creates a new slot.",false);
        var transfers=row();
        button(transfers,"Export selected card + history",()=>{
            var d=new SaveFileDialog{Filter="Cobra card history|*.cbrpack",FileName="Cobra-card-"+DateTime.Now.ToString("yyyyMMdd-HHmmss")};
            if(d.ShowDialog(dialog)==true){store.ExportHistory(d.FileName);MessageBox.Show(dialog,"Card and history exported.");}
        });
        button(transfers,"Import into new slot",()=>{
            var d=new OpenFileDialog{Filter="Cobra card history|*.cbrpack"};
            if(d.ShowDialog(dialog)==true){var n=store.ImportHistory(d.FileName);MessageBox.Show(dialog,"Imported "+n+" versions. New card selected.");}
        });
        var actions=row();
        button(actions,"Save arcade settings",()=>{
            foreach(var read in readers)read();
            if(changes["model1"]!="Default"&&changes["model2"]!="Default"&&changes["device1"]!="0"&&changes["device1"]==changes["device2"])throw new IOException("Choose different devices for P1 and P2.");
            changes["direct"]=direct.SelectedIndex.ToString();changes["exit"]=keys[exit.SelectedIndex].ToString();
            store.ArcadeSave(changes);
            Preset(settings,preset.SelectedIndex);store.Save(0,settings);dialog.Close();
        }).FontWeight=FontWeights.Bold;
        button(actions,"Close",dialog.Close);
        dialog.ShowDialog();
    }
}
}
