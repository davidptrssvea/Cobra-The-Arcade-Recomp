// CBR2 World. Standalone .NET Framework launcher. All paths are relative to its own directory.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Markup;
using System.Windows.Media;
using System.Windows.Media.Imaging;
using System.Windows.Shell;
using System.Windows.Threading;
using Microsoft.Win32;
using Path = System.IO.Path;

namespace CbrLauncher
{
    // Use UTF-8 without a BOM. The game's ini reader expects the very first byte to start a key.
    sealed partial class Storage
    {
        public readonly string Root, Cards;
        public readonly SortedDictionary<int, string> Names = new SortedDictionary<int,string>();
        public int Selected;
        public const int Slots = 99;
        const int Bytes = 69;
        public static readonly string[] Keys = { "resolution", "crt", "aa", "af", "vsync", "master", "cobra_wide", "cobra_hud", "window_mode", "cobra_hide_sight", "cobra_output_fps", "cobra_low_latency", "sight","p2_sight","sight_size","p2_sight_size","sight_thickness","p2_sight_thickness","cobra_p2_hide_sight","cobra_latency_meter","cobra_japanese" };
        public static readonly string[] Defaults = { "720p", "0", "0", "16", "1", "75", "0", "0", "0", "0", "60", "0", "standard","red-square","100","100","100","100","0","0","0" };
        static readonly UTF8Encoding Utf8 = new UTF8Encoding(false, true);
        public Storage(string root)
        {
            Root = Path.GetFullPath(root);
            Cards = Path.Combine(Root, "cards");
            Reload();
        }
        public static readonly int[] CabinetChoices={1,2,3,4,8,9,10};
        static readonly string[] CabinetNames={"cobra_test_key","cobra_service_key","cobra_enter_key"};
        public int[] CabinetKeys()
        {
            var values=Read(Settings);
            var result=new[]{2,3,4};
            for(int i=0;i<3;i++){
                string raw;
                int key;
                if(values.TryGetValue(CabinetNames[i],out raw) && int.TryParse(raw,out key) &&
                    CabinetChoices.Contains(key))result[i]=key;
            }
            return result.Distinct().Count()==3 ? result : new[]{2,3,4};
        }
        public void SaveCabinet(int[] keys)
        {
            if(keys.Length!=3 || keys.Distinct().Count()!=3 || !keys.All(k=>CabinetChoices.Contains(k)))
                throw new InvalidDataException("Choose three different function keys.");
            var values=Read(Settings);
            foreach(var pair in values){
                int code;
                if(Regex.IsMatch(pair.Key,@"^(keys_)?(shoot|reload|start|coin|fullscreen|screenshot)$", RegexOptions.IgnoreCase)
                   && int.TryParse(pair.Value,out code) && keys.Contains(code-289))
                    throw new InvalidDataException("F"+(code-289)+" is already assigned to "+pair.Key+". Choose another key.");
            }
            var changes=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
            for(int i=0;i<3;i++)changes[CabinetNames[i]]=keys[i].ToString(CultureInfo.InvariantCulture);
            Change(Settings,changes);
        }
        public string Game { get { return Path.Combine(Root, "CobraWorld.exe"); } }
        public string Settings { get { return Path.Combine(Root, "cobra.ini"); } }
        public string Profiles { get { return Path.Combine(Root, "launcher-presets.ini"); } }
        public string BackupFolder { get {return Path.Combine(Cards,"backup");} }
        readonly HashSet<int> manualCopies=new HashSet<int>();
        public string SplitMode {
            get {
                string mode;
                return Read(Profiles).TryGetValue("pair.split",out mode) && (mode=="fill" || mode=="fit") ? mode : "";
            }
        }
        public void SaveSplitMode(string mode)
        {
            if(mode!="" && mode!="fit" && mode!="fill")throw new ArgumentException("Invalid layout.");
            Change(Profiles,new Dictionary<string,string>{{"pair.split",mode==""?"window":mode}});
        }
        public bool GyroEnabled { get; private set; }
        public int GyroGain { get; private set; }
        public bool OutputsEnabled { get; private set; }
        string Index { get { return Path.Combine(Cards, "index.ini"); } }
        public static string Key(int id)
        {
            if (id < 1 || id > Slots) throw new ArgumentOutOfRangeException("id");
            return "slot" + id.ToString("00", CultureInfo.InvariantCulture);
        }
        public string FileFor(int id) { return Path.Combine(Cards, Key(id) + ".cbr"); }
        public static string Name(string input)
        {
            string s = (input ?? "").Trim();
            if (s.Length == 0 || s.Length > 24 || s.Any(Char.IsControl))
                throw new ArgumentException("Enter a name with 1 to 24 characters.");
            return s;
        }

        // Stock Windows paths only. Do not follow junctions introduced into the wallet.
        static void Check(string file)
        {
            try
            {
                if ((File.GetAttributes(file) & FileAttributes.ReparsePoint) != 0)
                    throw new IOException("File links are not supported here. Check " + file);
            }
            catch (FileNotFoundException) {}
            catch (DirectoryNotFoundException) {}
        }
        void EnsureCards()
        {
            Check(Cards);
            Directory.CreateDirectory(Cards);
            Check(Cards);
        }
        static string[] Lines(string file)
        {
            Check(file);
            return File.Exists(file) ? File.ReadAllLines(file, Utf8) : new string[0];
        }
        static Dictionary<string,string> Read(string file)
        {
            var values = new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
            foreach (var line in Lines(file))
            {
                int i = line.IndexOf('=');
                if (i > 0) values[line.Substring(0,i)] = line.Substring(i+1);
            }
            return values;
        }
        static void Change(string file, Dictionary<string,string> changes)
        {
            var previous = new List<string>(Lines(file));
            var found = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
            for (int i=0; i<previous.Count; ++i)
            {
                int eq = previous[i].IndexOf('=');
                if (eq < 1) continue;
                string key = previous[i].Substring(0,eq);
                string value;
                if (changes.TryGetValue(key, out value))
                {
                    previous[i] = key + "=" + value;
                    found.Add(key);
                }
            }
            foreach (var pair in changes)
                if (!found.Contains(pair.Key)) previous.Add(pair.Key + "=" + pair.Value);
            Atomic(file, Utf8.GetBytes(string.Join("\r\n",previous) + "\r\n"), true);
        }
        static void Atomic(string dest, byte[] data, bool allowReplace)
        {
            Check(dest);
            string part = dest + ".tmp-" + Guid.NewGuid().ToString("N");
            try
            {
                using (var stream = new FileStream(part, FileMode.CreateNew, FileAccess.Write, FileShare.None))
                {
                    stream.Write(data,0,data.Length);
                    stream.Flush(true);
                }
                if (allowReplace && File.Exists(dest)) File.Replace(part,dest,null);
                else File.Move(part,dest);
            }
            finally { if (File.Exists(part)) File.Delete(part); }
        }
        public void Reload()
        {
            Check(Cards);
            var ini = Read(Index);
            string value;
            int id;
            var profile = Read(Profiles);
            int gain;
            OutputsEnabled = Read(Settings).TryGetValue("cobra_outputs",out value) && value=="1";
            GyroEnabled = profile.TryGetValue("gyro.enabled",out value) && value=="1";
            GyroGain = profile.TryGetValue("gyro.sensitivity",out value) &&
                Int32.TryParse(value,NumberStyles.None,CultureInfo.InvariantCulture,out gain) &&
                gain>=25 && gain<=300 ? gain : 100;
            Names.Clear();
            Names[0] = "No card";
            manualCopies.Clear();
            if(Directory.Exists(BackupFolder))
            {
                Check(BackupFolder);
                foreach(string file in Directory.EnumerateFiles(BackupFolder,"slot??-*.cbr"))
                {
                    var slot=Regex.Match(Path.GetFileName(file),@"^slot([0-9]{2})-",RegexOptions.IgnoreCase);
                    if(slot.Success)manualCopies.Add(Int32.Parse(slot.Groups[1].Value,CultureInfo.InvariantCulture));
                }
            }
            for (int i=1; i<=Slots; i++)
            {
                if (ini.TryGetValue(Key(i), out value) && !String.IsNullOrWhiteSpace(value)) Names[i]=value;
                else if (File.Exists(FileFor(i)) || HasCopies(i)) Names[i]="Card "+i.ToString("00");
            }
            Selected = ini.TryGetValue("active",out value) && Int32.TryParse(value,out id)
                && Names.ContainsKey(id) ? id : 0;
        }
        public void Select(int id)
        {
            if (!Names.ContainsKey(id)) throw new ArgumentException("Unknown card.");
            if (Selected == id) return;
            EnsureCards();
            Change(Index,new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase){{"active",id.ToString()}});
            Selected = id;
        }
        public void Rename(int id, string name)
        {
            EnsureCards();
            name = Name(name);
            Change(Index,new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase){{Key(id),name}});
            Names[id]=name;
        }

        public enum CardState { None, New, Saved, Error }
        public CardState State(int id)
        {
            if (id==0) return CardState.None;
            try
            {
                string file = FileFor(id);
                Check(Cards);
                Check(file);
                if (Directory.Exists(file)) return CardState.Error;
                if (!File.Exists(file)) return HasCopies(id) ? CardState.Error : CardState.New;
                var info = new FileInfo(file);
                return info.Length == Bytes && !info.IsReadOnly ? CardState.Saved : CardState.Error;
            }
            catch (IOException) { return CardState.Error; }
            catch (UnauthorizedAccessException) { return CardState.Error; }
        }
        static byte[] CardCopy(string source)
        {
            Check(source);
            if (!source.EndsWith(".cbr",StringComparison.OrdinalIgnoreCase) &&
                !source.EndsWith(".cbr.bak",StringComparison.OrdinalIgnoreCase))
                throw new IOException("Select a .cbr card file or its .cbr.bak backup.");
            using (var f=new FileStream(source, FileMode.Open, FileAccess.Read, FileShare.Read))
            {
                if (f.Length!=Bytes) throw new IOException("A Cobra card must be exactly 69 bytes.");
                using (var reader = new BinaryReader(f))
                {
                    var bytes = reader.ReadBytes(Bytes);
                    if (bytes.Length!=Bytes) throw new IOException("Could not read the entire card.");
                    return bytes;
                }
            }
        }
        public int Add(string name, string import)
        {
            name = Name(name);
            EnsureCards();
            int id = Enumerable.Range(1,Slots).FirstOrDefault(i =>
                !Names.ContainsKey(i) && State(i)==CardState.New && !File.Exists(FileFor(i)+".bak"));
            if (id==0) throw new IOException("All card slots are in use.");
            // Only import an exact copy into a new slot. Blank tracks are issued by the game itself.
            if (import!=null)
            {
                var bytes=CardCopy(import);
                if(Decode(bytes)==null)
                    throw new IOException("The checksum is invalid or CBR2 cannot read this card. Choose another file.");
                Atomic(FileFor(id),bytes,false);
            }
            Change(Index,new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase)
                { {Key(id),name}, {"active",id.ToString()} });
            Names[id]=name;
            Selected=id;
            return id;
        }
        public string Backup(int id)
        {
            EnsureCards();
            var bytes=CardCopy(FileFor(id));
            if(Decode(bytes)==null)throw new IOException("This card file is damaged. Choose an earlier backup.");
            var dir=BackupFolder;
            Check(dir);
            Directory.CreateDirectory(dir);
            Check(dir);
            var file=Key(id)+"-"+DateTime.Now.ToString("yyyyMMdd-HHmmss-fff", CultureInfo.InvariantCulture)+".cbr";
            string dest=Path.Combine(dir,file);
            Atomic(dest,bytes,false);
            manualCopies.Add(id);
            return dest;
        }
        public bool HasCopies(int id)
        {
            return id>0 && (manualCopies.Contains(id) || File.Exists(FileFor(id)+".bak"));
        }
        public string[] Copies(int id)
        {
            var result=new List<string>();
            string prior=FileFor(id)+".bak";
            Check(Cards);
            if(File.Exists(prior))result.Add(prior);
            if(Directory.Exists(BackupFolder))
            {
                Check(BackupFolder);
                result.AddRange(Directory.EnumerateFiles(BackupFolder,Key(id)+"-*.cbr"));
            }
            return result.OrderByDescending(File.GetLastWriteTimeUtc).ToArray();
        }
        static Track Decode(byte[] data)
        {
            string home=AppDomain.CurrentDomain.BaseDirectory;
#if RENDER_ONLY
            home=Path.GetFullPath(Path.Combine(home,".."));
#endif
            return Track.Decode(Path.Combine(home,"CBR2.elf"),data);
        }
        public Track Inspect(int id)
        {
            return State(id)==CardState.Saved?InspectFile(FileFor(id)):null;
        }
        public Track InspectFile(string file)
        {
            try { return Decode(CardCopy(file)); }
            catch(IOException) { return null; }
            catch(UnauthorizedAccessException) { return null; }
        }

        // Read profile 0 from the game. Other profiles are independent local presets.
        public string[] Values(int profile)
        {
            var dict = Read(profile==0 ? Settings : Profiles);
            string prefix = profile==0 ? "" : "p"+profile+".";
            var result = (string[])Defaults.Clone();
            for(int i=0;i<Keys.Length;i++)
            {
                string value;
                if(dict.TryGetValue(prefix+Keys[i],out value)) result[i]=value;
                else if(profile!=0 && i<6) return null;
            }
            if(!new[]{"60","90","120","144","0"}.Contains(result[10]))result[10]="60";
            if(result[6]!="1" && result[6]!="2")result[6]="0";
            if(result[20]!="1")result[20]="0";
            if(result[11]!="1")result[11]="0";
            if(result[9]!="1")result[9]="0";
            if(!dict.ContainsKey(prefix+Keys[18]))result[18]=result[9];
            for(int i=14;i<18;i++){
                int n;
                if(!int.TryParse(result[i],out n)||n<50||n>(i<16?250:300))result[i]="100";
            }
            if(result[8]!="1" && result[8]!="2")result[8]="0";
            return result;
        }
        public void Save(int profile, string[] values)
        {
            var changes=new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase);
            string prefix=profile==0 ? "" : "p"+profile+".";
            for(int i=0;i<Keys.Length;i++) changes.Add(prefix+Keys[i],values[i]);
            Change(profile==0 ? Settings : Profiles,changes);
        }
        // A global opt-in. Loading an old audio/video preset must not switch it on.
        public void SaveOutputs(bool enabled)
        {
            Change(Settings,new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase) {
                {"cobra_outputs",enabled?"1":"0"}
            });
            OutputsEnabled=enabled;
        }
        public void SaveGyro(bool enabled, int gain)
        {
            if(gain<25 || gain>300)throw new ArgumentOutOfRangeException("gain");
            Change(Profiles,new Dictionary<string,string>(StringComparer.OrdinalIgnoreCase) {
                {"gyro.enabled",enabled?"1":"0"},
                {"gyro.sensitivity",gain.ToString(CultureInfo.InvariantCulture)}
            });
            GyroEnabled=enabled;
            GyroGain=gain;
        }
        ProcessStartInfo CleanCommand()
        {
            var start = new ProcessStartInfo(Game) { WorkingDirectory=Root, UseShellExecute=false };
            var env = start.EnvironmentVariables;
            foreach(string k in env.Keys.Cast<string>().ToArray())
                if (Regex.IsMatch(k,@"^(CBR_|TC4_|VPN3_|PS2X_|KZGS_|OVERRIDE_)", RegexOptions.IgnoreCase)) env.Remove(k);
            Configure(start);
            return start;
        }
        public string PairLibrary { get {return Path.Combine(Root,"cbrpair.dll");} }
        public void ValidatePair()
        {
            if(!File.Exists(PairLibrary))throw new IOException("cbrpair.dll is missing from the game folder.");
            if(!File.Exists(Game))throw new IOException("CobraWorld.exe is missing from the game folder.");
        }
        public static readonly string[] PairInputs={"","m1","12","rr","dd","ss"};
        // Pair choices are kept only for this dialog. Never modify the solo selection
        // and never format, spend, or copy a card as a side effect of choosing it.
        public SeatCard Seat(int slot)
        {
            if(slot<1 || slot>Slots || !Names.ContainsKey(slot))return null;
            var track=Inspect(slot);
            if(track==null || track.Raw[61]<1 || track.Raw[61]>64)return null;
            return new SeatCard(slot,track);
        }
        public void CheckSeats(SeatCards cards)
        {
            if(cards==null || cards.First==null || cards.Second==null)
                throw new IOException("Select a valid card for each player.");
            if(cards.First.SameAs(cards.Second))
                throw new IOException("Select two different cards. You cannot use two copies of the same card.");
            // Re-read both tracks at launch: an external write, eject, damaged CRC,
            // exhausted track, or permission change must not silently change the pair.
            foreach(var selected in new[]{cards.First,cards.Second})
            {
                var current=Seat(selected.Slot);
                if(current==null || !selected.Track.Raw.SequenceEqual(current.Track.Raw))
                    throw new IOException("Card "+selected.Slot.ToString("00")+" has changed or is no longer available. Select your cards again.");
            }
        }
        public ProcessStartInfo[] PairCommands(string input="",SeatCards cards=null,bool hd=false,bool sound=false,string split="")
        {
            if(!PairInputs.Contains(input))throw new ArgumentException("Unknown control scheme.");
            if(cards!=null)CheckSeats(cards);
            string token=Guid.NewGuid().ToString("N");
            var pedals=new[]{PairPedal(1),PairPedal(2)};
            CheckPedals(pedals[0],pedals[1]);
            var pair=new[]{CleanCommand(),CleanCommand()};
            for(int i=0;i<2;i++)
            {
                var env=pair[i].EnvironmentVariables;
                env["CBR_PAIR_TOKEN"]=token;
                env["CBR_PAIR_SIDE"]=(i+1).ToString(CultureInfo.InvariantCulture);
                if(pedals[i]!="Default")
                    env["CBR_PAIR_PEDAL"]=KeyInterop.VirtualKeyFromKey((Key)Enum.Parse(typeof(Key),pedals[i])).ToString(CultureInfo.InvariantCulture);
                if(input.Length>0)env["CBR_PAIR_INPUT"]=input;
                if(hd)env["CBR_PAIR_HD"]="1";
                if(split=="fit" || split=="fill")env["CBR_PAIR_SPLIT"]=split;
                if(sound && i==1)env["CBR_PAIR_SOUND"]="1";
                if(cards!=null)
                {
                    int slot=(i==0?cards.First:cards.Second).Slot;
                    env["CBR_PAIR_CARDS"]="1";
                    env["CBR_CARD_FILE"]="cards/"+Key(slot)+".cbr";
                }
            }
            return pair;
        }
        public ProcessStartInfo Command(bool practice=false)
        {
            var start=CleanCommand();
            var env=start.EnvironmentVariables;
            // The input backend is opt-in. Never mutate the launcher, user or system environment.
            if(GyroEnabled)
            {
                env["CBR_GYRO"]="1";
                env["CBR_GYRO_SENSITIVITY"]=GyroGain.ToString(CultureInfo.InvariantCulture);
            }
            if (practice)
            {
                // In-memory PRC is independent of every wallet slot, including damaged ones.
                env["CBR_PRACTICE"]="1";
                return start;
            }
            if (Selected!=0)
            {
                var state=State(Selected);
                if (state==CardState.Error || (state==CardState.Saved && Inspect(Selected)==null))
                    throw new IOException("Check the card file or select another card.");
                env["CBR_CARD_FILE"]="cards/"+Key(Selected)+".cbr";
            }
            return start;
        }
    }

    // Filename and local display name do not identify a track. A restored .bak
    // can occupy a different slot while still holding an exact duplicate card.
    sealed class SeatCard
    {
        public readonly int Slot;
        public readonly Track Track;
        public SeatCard(int slot,Track track){Slot=slot;Track=track;}
        public bool SameAs(SeatCard other)
        {
            return other!=null && (Slot==other.Slot || Track.Raw.SequenceEqual(other.Track.Raw));
        }
    }
    sealed class SeatCards
    {
        public readonly SeatCard First,Second;
        public SeatCards(SeatCard first,SeatCard second){First=first;Second=second;}
    }

    // Read-only card details. CBR2's own tables supply the 16-bit checksum and glyphs.
    sealed class Track
    {
        public byte[] Raw;
        public string Player;
        static readonly string[] Modes={"Normal","Eternal","Burst","Extreme"};
        public string Mode { get {return Modes[Word(51)>>14];} }
        public string Uses { get {return Raw[61]==0x80?"Locked":Raw[61]+" left";} }
        int Word(int i){return Raw[i] | (Raw[i+1]<<8);}
        int Num(int i){return Word(i)|(Raw[i+2]<<16);}
        public int Points { get {return Num(57);} }
        public int Plays { get { return (int)(BitConverter.ToUInt32(Raw,9)>>22); } }
        public int Remaining;
        public int Upgrade(int i){return (Word(55)>>(5*i))&7;}
        public bool Clear(int p,int story){return (Word(51)&(1<<(p+story*2)))!=0;}
        public int Score(int p,int story){return (Num(17+p*15+story*3)&0x7FFFFF)*10;}
        public static Track Decode(string elf,byte[] card)
        {
            if(card.Length!=69||!File.Exists(elf))return null;
            byte[] check,table,levels;
            using(var file=new BinaryReader(File.Open(elf,FileMode.Open,FileAccess.Read,FileShare.ReadWrite)))
            {
                file.BaseStream.Position=0x48CC90; check=file.ReadBytes(512);
                file.BaseStream.Position=0x391290; table=file.ReadBytes(512);
                file.BaseStream.Position=0x391250; levels=file.ReadBytes(60);
            }
            if(check.Length!=512||table.Length!=512||levels.Length!=60)return null;
            int code=0;
            for(int i=0;i<67;i++) code=((code<<8)&65535)^BitConverter.ToUInt16(check,2*((code>>8)^card[i]));
            if(code != BitConverter.ToUInt16(card,67) || card.All(b=>b==0))return null;
            var sjis=Encoding.GetEncoding(932);
            var name=new StringBuilder();
            for(int i=0;i<9;i++)name.Append(sjis.GetString(table,card[i]*2,2));
            var result=new Track{Raw=card,Player=name.ToString().Normalize(NormalizationForm.FormKC).TrimEnd()};
            int level=result.Upgrade(0)+result.Upgrade(1)+result.Upgrade(2);
            result.Remaining=level>=15 ? -1 : Math.Max(0,BitConverter.ToInt32(levels,4*level)-result.Points);
            return result;
        }
    }

    static class UI
    {
        public const int Width=1160, Height=742;
        public const string Ink="#0C0D18", Panel="#141629", Panel2="#1A1D34", Line="#32354C";
        public const string White="#FEFDFA", Text="#CBD0E1", Muted="#A0A9C3", Gold="#FFD263", Mint="#7CE5C3";
        public const string Violet="#C1B5FF", Red="#FFA4A8", Font="Segoe UI", Bold="Segoe UI Semibold";
        public const string Display="Segoe UI Black", Icon="Segoe MDL2 Assets";
        static readonly Dictionary<string,SolidColorBrush> brushes=new Dictionary<string,SolidColorBrush>();
        static readonly ControlTemplate Template = (ControlTemplate)XamlReader.Parse(
            @"<ControlTemplate xmlns='http://schemas.microsoft.com/winfx/2006/xaml/presentation'
                xmlns:x='http://schemas.microsoft.com/winfx/2006/xaml' TargetType='Button'>
                <Border x:Name='frame' CornerRadius='8' Background='{TemplateBinding Background}'
                     BorderBrush='{TemplateBinding BorderBrush}' BorderThickness='{TemplateBinding BorderThickness}'>
                  <Grid>
                    <Border x:Name='tint' CornerRadius='7' Background='Transparent'/>
                    <ContentPresenter VerticalAlignment='Center' HorizontalAlignment='Center'/>
                  </Grid>
                </Border>
                <ControlTemplate.Triggers>
                    <Trigger Property='IsMouseOver' Value='True'>
                      <Setter TargetName='tint' Property='Background' Value='#18FFFFFF'/>
                    </Trigger>
                    <Trigger Property='IsKeyboardFocused' Value='True'>
                      <Setter TargetName='frame' Property='BorderBrush' Value='#FFFFFF'/>
                    </Trigger>
                    <Trigger Property='IsPressed' Value='True'>
                      <Setter TargetName='tint' Property='Background' Value='#28000000'/>
                    </Trigger>
                    <Trigger Property='IsEnabled' Value='False'>
                      <Setter TargetName='frame' Property='Opacity' Value='.45'/>
                    </Trigger>
                </ControlTemplate.Triggers>
            </ControlTemplate>");
        public static SolidColorBrush Color(string hex)
        {
            SolidColorBrush result;
            if (!brushes.TryGetValue(hex, out result))
            {
                result=(SolidColorBrush)new BrushConverter().ConvertFromString(hex);
                result.Freeze();
                brushes.Add(hex,result);
            }
            return result;
        }
        public static LinearGradientBrush Fade(string from, string to, double angle=0)
        {
            return new LinearGradientBrush(Color(from).Color,Color(to).Color,angle);
        }
        public static T At<T>(Canvas parent,T item,double x,double y,double w,double h) where T:FrameworkElement
        {
            Canvas.SetLeft(item,x); Canvas.SetTop(item,y);
            if(w>0) item.Width=w;
            if(h>0) item.Height=h;
            parent.Children.Add(item);
            return item;
        }
        public static Border Box(Canvas c,double x,double y,double w,double h,string fill,string line=null,double radius=12)
        {
            return At(c,new Border{Background=Color(fill), CornerRadius=new CornerRadius(radius),
                BorderBrush=Color(line??"Transparent"), BorderThickness=new Thickness(line==null?0:1)},x,y,w,h);
        }
        public static TextBlock Label(Canvas c,string value,double x,double y,double w,double size=16,
                                        string color=White,string font=Font,double line=0)
        {
            var t=new TextBlock{Text=value, FontSize=size, FontFamily=new FontFamily(font), Foreground=Color(color),
                               TextTrimming=TextTrimming.CharacterEllipsis};
            if(line>0) { t.TextWrapping=TextWrapping.Wrap; t.LineHeight=line; }
            return At(c,t,x,y,w,0);
        }
        public static void Symbol(Canvas c,string s,double x,double y,double size=19,string color=White)
        {
            Label(c,s,x,y,size+8,size,color,Icon);
        }
        public static Button Btn(Canvas c,string label,Action act,double x,double y,double w,double h,
                                 string fill=Panel2,string color=White,string border=Line,double size=15,string icon=null)
        {
            var row=new StackPanel{Orientation=Orientation.Horizontal};
            if(icon!=null) row.Children.Add(new TextBlock{Text=icon, FontFamily=new FontFamily(Icon),FontSize=size+1,
                    Margin=new Thickness(0,0,label.Length>0?10:0,0),VerticalAlignment=VerticalAlignment.Center});
            if(label.Length>0) row.Children.Add(new TextBlock{Text=label,FontFamily=new FontFamily(Bold),FontSize=size});
            var b=new Button{Content=row, Template=Template, Background=Color(fill), Foreground=Color(color),
                         BorderBrush=Color(border), BorderThickness=new Thickness(1), Cursor=Cursors.Hand};
            AutomationProperties.SetName(b,label);
            if(act!=null) b.Click+=delegate { act(); };
            return At(c,b,x,y,w,h);
        }
        public static Button ActionButton(Canvas c,string label,Action act,double x,double y,double w,double h,string icon=null)
        {
            var b=Btn(c,label,act,x,y,w,h,Gold,"#1E1308","#FFDC81",h>54?20:16,icon);
            b.Background=Fade("#FFE087","#FFBE45",78);
            return b;
        }
        public static void Mark(Canvas c,double x,double y)
        {
            for(int i=0;i<3;i++)
            {
                var p=new System.Windows.Shapes.Path{
                    Data=Geometry.Parse("M 0 0 L 10 0 22 17 10 34 0 34 12 17 Z"),
                    Fill=Color(new[]{"#FF664D","#FF9C49",Gold}[i])};
                At(c,p,x+13*i,y,22,34);
            }
        }
        public static BitmapSource Picture(string key)
        {
            var pic = new BitmapImage();
            using (var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream(key))
            {
                pic.BeginInit(); pic.StreamSource=stream; pic.CacheOption=BitmapCacheOption.OnLoad; pic.EndInit();
            }
            pic.Freeze();
            return pic;
        }
        public static void Stars(Canvas c,double x,double y,double w,double h,int count)
        {
            var random=new Random(13);
            var art=new DrawingGroup();
            using(var g=art.Open())
            {
                g.DrawRectangle(Brushes.Transparent,null,new Rect(0,0,w,h));
                for(int i=0;i<count;i++)
                {
                    var pt=new Point(random.NextDouble()*w,random.NextDouble()*h);
                    double r=i%19==0?1.1:.6;
                    g.DrawEllipse(Color(i%5==0?"#998CA6F6":"#67E5DFFD"),null,pt,r,r);
                }
            }
            art.Freeze();
            At(c,new Image{Source=new DrawingImage(art)},x,y,w,h).IsHitTestVisible=false;
        }
    }

    // Two processes share a launch token. Never find a player by its executable name:
    // another session or a hidden QA run can legitimately be using the same build.
    sealed class LocalPair
    {
        public static Int32Rect[] Split(Int32Rect bounds)
        {
            int half=bounds.Width/2;
            return new[]{new Int32Rect(bounds.X,bounds.Y,half,bounds.Height),
                new Int32Rect(bounds.X+half,bounds.Y,bounds.Width-half,bounds.Height)};
        }
        public static Int32Rect[] Placement(Int32Rect work,int extraW,int extraH)
        {
            int gap=Math.Max(4,Math.Min(work.Width,work.Height)/100);
            int roomX=(work.Width-3*gap)/2-extraW;
            int roomY=work.Height-2*gap-extraH;
            int clientW=Math.Min(roomX,roomY*16/9);
            if(clientW<1)throw new IOException("This display does not have room for two game windows.");
            int width=clientW+extraW, height=clientW*9/16+extraH;
            int left=work.X+(work.Width-2*width-gap)/2;
            int top=work.Y+(work.Height-height)/2;
            return new[]{new Int32Rect(left,top,width,height),new Int32Rect(left+width+gap,top,width,height)};
        }
        public static Int32Rect Fit(Int32Rect work,int extraW,int extraH)
        {
            int margin=Math.Max(4,Math.Min(work.Width,work.Height)/100);
            int roomX=work.Width-2*margin-extraW,roomY=work.Height-2*margin-extraH;
            int clientW=Math.Min(roomX,roomY*16/9);
            if(clientW<1)throw new IOException("This display does not have room for a game window.");
            int width=clientW+extraW,height=clientW*9/16+extraH;
            return new Int32Rect(work.X+(work.Width-width)/2,work.Y+(work.Height-height)/2,width,height);
        }
        public sealed class Screen
        {
            public readonly IntPtr Handle;
            public readonly Int32Rect Work,Bounds;
            public Screen(IntPtr handle,Int32Rect work,Int32Rect? bounds=null){Handle=handle;Work=work;Bounds=bounds??work;}
            public string RelativeTo(Screen other)
            {
                int x=Work.X+Work.Width/2-other.Work.X-other.Work.Width/2;
                int y=Work.Y+Work.Height/2-other.Work.Y-other.Work.Height/2;
                string direction=Math.Abs(x)>Math.Abs(y)?(x<0?"left":"right"):(y<0?"above":"below");
                return direction+" · "+Work.Width+" × "+Work.Height;
            }
        }
#if !RENDER_ONLY
        [StructLayout(LayoutKind.Sequential)] struct R
        {
            public int left,top,right,bottom;
            public int W {get{return right-left;}}
            public int H {get{return bottom-top;}}
        }
        [StructLayout(LayoutKind.Sequential)] struct Monitor
        {
            public int size;
            public R bounds,work;
            public uint flags;
        }
        delegate bool WindowVisitor(IntPtr window,IntPtr data);
        delegate bool DisplayVisitor(IntPtr screen,IntPtr dc,IntPtr rect,IntPtr param);
        [DllImport("user32.dll")] static extern bool EnumDisplayMonitors(IntPtr dc,IntPtr clip,DisplayVisitor callback,IntPtr arg);
        [DllImport("user32.dll")] static extern IntPtr SetThreadDpiAwarenessContext(IntPtr context);
        [DllImport("user32.dll")] static extern bool EnumWindows(WindowVisitor visitor,IntPtr data);
        [DllImport("user32.dll")] static extern uint GetWindowThreadProcessId(IntPtr window,out uint process);
        [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern int GetClassName(IntPtr window,StringBuilder name,int length);
        [DllImport("user32.dll")] static extern bool IsWindowVisible(IntPtr window);
        [DllImport("user32.dll")] static extern IntPtr GetForegroundWindow();
        [DllImport("user32.dll")] static extern bool SetForegroundWindow(IntPtr window);
        [DllImport("user32.dll")] static extern IntPtr MonitorFromWindow(IntPtr window,uint mode);
        [DllImport("user32.dll",CharSet=CharSet.Unicode)] static extern bool GetMonitorInfo(IntPtr monitor,ref Monitor info);
        [DllImport("user32.dll")] static extern bool GetWindowRect(IntPtr window,out R rect);
        [DllImport("user32.dll")] static extern bool GetClientRect(IntPtr window,out R rect);
        [DllImport("user32.dll")] static extern bool SetWindowPos(IntPtr window,IntPtr after,int x,int y,int w,int h,uint flags);
        [DllImport("user32.dll")] static extern bool PostMessage(IntPtr window,uint msg,IntPtr wparam,IntPtr lparam);

        // Use the same native pixel space for monitor work areas, window frames and placement.
        // Restore WPF's previous DPI context before any managed UI operation.
        struct NativePixels : IDisposable
        {
            readonly IntPtr previous;
            public NativePixels(bool enable)
            {
                try {previous=enable?SetThreadDpiAwarenessContext(new IntPtr(-4)):IntPtr.Zero;}
                catch(EntryPointNotFoundException){previous=IntPtr.Zero;}
            }
            public void Dispose()
            {
                if(previous!=IntPtr.Zero)SetThreadDpiAwarenessContext(previous);
            }
        }
        static Screen ReadScreen(IntPtr handle)
        {
            var monitor=new Monitor{size=Marshal.SizeOf(typeof(Monitor))};
            if(handle==IntPtr.Zero || !GetMonitorInfo(handle,ref monitor) ||
               monitor.work.W<1 || monitor.work.H<1)return null;
            return new Screen(handle,new Int32Rect(monitor.work.left,monitor.work.top,monitor.work.W,monitor.work.H),
                new Int32Rect(monitor.bounds.left,monitor.bounds.top,monitor.bounds.W,monitor.bounds.H));
        }
        public static Screen[] Screens(Window host)
        {
            var owner=new WindowInteropHelper(host).Handle;
            using(new NativePixels(true))
            {
                var main=ReadScreen(MonitorFromWindow(owner,2));
                if(main==null)throw new IOException("Could not read the display work area.");
                var screens=new List<Screen>{main};
                EnumDisplayMonitors(IntPtr.Zero,IntPtr.Zero,delegate(IntPtr handle,IntPtr dc,IntPtr rect,IntPtr data){
                    var item=ReadScreen(handle);
                    if(item!=null && !screens.Any(s=>s.Handle==handle || s.Work.Equals(item.Work)))screens.Add(item);
                    return true;
                },IntPtr.Zero);
                return screens.ToArray();
            }
        }

        readonly Process[] players=new Process[2];
        readonly IntPtr[] windows=new IntPtr[2];
        readonly bool[] closeSent=new bool[2];
        readonly DispatcherTimer timer=new DispatcherTimer{Interval=TimeSpan.FromMilliseconds(125)};
        readonly Stopwatch elapsed=new Stopwatch();
        readonly Window host;
        readonly IntPtr owner;
        readonly Screen primary,secondary;
        bool checkScale,splitScreen;
        [DllImport("user32.dll")] static extern bool IsIconic(IntPtr window);
        [DllImport("user32.dll")] static extern int GetWindowLongW(IntPtr window,int index);
        void SplitFocus()
        {
            if(!splitScreen)return;
            var foreground=GetForegroundWindow();
            bool active=foreground==windows[0] || foreground==windows[1];
            for(int i=0;i<2;i++){
                var h=windows[i];
                if(Owned(i,h) && ((GetWindowLongW(h,-20)&8)!=0)!=active)
                    SetWindowPos(h,new IntPtr(active?-1:-2),0,0,0,0,0x4013);
            }
        }
        readonly Action<string> done;
        readonly Action waiting;
        bool ready,stopping,notified;
        string error;
        public LocalPair(Window launcher,Screen second,Action waitingForExit,Action<string> finished)
        {
            host=launcher;
            owner=new WindowInteropHelper(host).Handle;
            var screens=Screens(host);
            primary=screens[0];
            if(second!=null)
            {
                secondary=screens.Skip(1).FirstOrDefault(s=>s.Handle==second.Handle);
                if(secondary==null)throw new IOException("The display setup has changed. Choose a layout again.");
            }
            waiting=waitingForExit;
            done=finished;
            timer.Tick+=delegate{Tick();};
        }
        public void Start(ProcessStartInfo[] commands)
        {
            splitScreen=secondary==null && commands.All(c=>c.EnvironmentVariables.ContainsKey("CBR_PAIR_SPLIT"));
            elapsed.Start();
            try
            {
                for(int i=0;i<2;i++)
                {
                    players[i]=Process.Start(commands[i]);
                    if(players[i]==null)throw new IOException("Could not open the game window.");
                }
            }
            catch(Exception e){Stop(e.Message);}
            timer.Start();
        }
        bool Live(int i)
        {
            return players[i]!=null && !players[i].HasExited;
        }
        bool Owned(int i,IntPtr handle)
        {
            uint pid;
            return handle!=IntPtr.Zero && Live(i) &&
                GetWindowThreadProcessId(handle,out pid)!=0 && pid==players[i].Id;
        }
        IntPtr Find(int i)
        {
            if(Owned(i,windows[i]))return windows[i];
            IntPtr result=IntPtr.Zero;
            EnumWindows(delegate(IntPtr handle,IntPtr data){
                uint pid;
                if(GetWindowThreadProcessId(handle,out pid)==0 || pid!=players[i].Id)return true;
                var name=new StringBuilder(64);
                if(GetClassName(handle,name,name.Capacity)>0 && name.ToString()=="GLFW30")
                {
                    result=handle;
                    return false;
                }
                return true;
            },IntPtr.Zero);
            windows[i]=result;
            return result;
        }
        bool Arrange(bool verify)
        {
            for(int i=0;i<2;i++)
            {
                var h=Find(i);
                if(!Owned(i,h) || !IsWindowVisible(h) || (splitScreen && IsIconic(h)))return false;
            }
            using(new NativePixels(true))
            {
                var left=ReadScreen(primary.Handle)??ReadScreen(MonitorFromWindow(owner,2));
                var right=secondary==null?null:ReadScreen(secondary.Handle);
                if(left==null)return false;
                if(right!=null && right.Handle==left.Handle)right=null;
                int[] dx=new int[2],dy=new int[2];
                R[] bounds=new R[2];
                for(int i=0;i<2;i++)
                {
                    R inner;
                    if(!GetWindowRect(windows[i],out bounds[i]) || !GetClientRect(windows[i],out inner) ||
                        inner.W<=0 || inner.H<=0)return false;
                    dx[i]=Math.Max(0,bounds[i].W-inner.W);
                    dy[i]=Math.Max(0,bounds[i].H-inner.H);
                }
                var boxes=splitScreen?Split(left.Bounds):right==null?Placement(left.Work,dx.Max(),dy.Max()):
                    new[]{Fit(left.Work,dx[0],dy[0]),Fit(right.Work,dx[1],dy[1])};
                for(int i=0;i<2;i++)
                {
                    var r=boxes[i];
                    // WM_DPICHANGED can resize a window on arrival at a monitor with different scaling.
                    if(verify && (splitScreen ?
                        bounds[i].left==r.X && bounds[i].top==r.Y && bounds[i].W==r.Width && bounds[i].H==r.Height :
                        Math.Abs(bounds[i].W-r.Width)<3 && Math.Abs(bounds[i].H-r.Height)<3))continue;
                    if(!Owned(i,windows[i]) || !SetWindowPos(windows[i],IntPtr.Zero,r.X,r.Y,r.Width,r.Height,
                            0x0004|0x0010|0x0200|0x4000))return false;
                }
            }
            return true;
        }
        public void Stop(string message)
        {
            if(stopping)return;
            stopping=true;
            error=message;
            elapsed.Restart();
        }
        void Shutdown()
        {
            for(int i=0;i<2;i++)
            {
                if(!Live(i))continue;
                if(!closeSent[i])
                {
                    var h=Find(i);
                    if(Owned(i,h))closeSent[i]=PostMessage(h,0x0010,IntPtr.Zero,IntPtr.Zero);
                }
            }
            if(Live(0)||Live(1)){
                // WM_CLOSE is only a request. Keep watching the exact children
                // and leave the launcher locked while the cards may be saving.
                if(!notified && elapsed.Elapsed.TotalSeconds>=15){
                    notified=true;
                    waiting();
                }
                return;
            }
            timer.Stop();
            foreach(var p in players)if(p!=null)p.Dispose();
            done(error);
        }
        void Tick()
        {
            if(stopping){Shutdown();return;}
            try
            {
                for(int i=0;i<2;i++)
                {
                    if(Live(i))continue;
                    int status=players[i].ExitCode;
                    Stop(status!=0?"Player "+(i+1)+" exited with error code "+status+".":
                        ready?null:"The game closed before both windows were ready.");
                    return;
                }
                if(ready)
                {
                    if(checkScale || splitScreen){checkScale=false;Arrange(true);}
                    SplitFocus();
                    return;
                }
                if(elapsed.Elapsed.TotalSeconds>60)
                {
                    Stop("The two game windows did not open within one minute.");
                    return;
                }
                if(!Arrange(false))return;
                checkScale=secondary!=null;
                ready=true;
                var fg=GetForegroundWindow();
                // Only change focus within this session. Leave unrelated foreground windows alone.
                if((fg==owner||Owned(1,fg)) && Owned(0,windows[0]))SetForegroundWindow(windows[0]);
                host.Hide();
                SplitFocus();
                timer.Interval=TimeSpan.FromMilliseconds(splitScreen?125:400);
            }
            catch(Exception e){Stop(e.Message);}
        }
#endif
    }


    sealed partial class Menu : Canvas
    {
        readonly Storage store;
        readonly Window host;
        readonly bool preview;
        int page;
        int resultFilter=-1;
        string[] initial,draft;
        Canvas modal;
        readonly List<UIElement> suspended = new List<UIElement>();
        readonly string[] pages={"Play","Player Cards","Settings","Help"};
        static readonly string[] crt={"Off","Arcade","Soft","Sharp","Royale","SD","DX"};
        static readonly string[] resolutions={"original","720p","1080p","4k"};
        static readonly string[] resLabels={"Original","720p","1080p","4K"};
        static readonly BitmapSource Cover=UI.Picture("orbit.png");

        public Menu(Window owner,Storage files,bool rendering)
        {
            host=owner;
            store=files;
            preview=rendering;
            Width=UI.Width; Height=UI.Height;
            ClipToBounds=true; Background=UI.Color(UI.Ink);
            TextOptions.SetTextFormattingMode(this,TextFormattingMode.Ideal);
            TextOptions.SetTextRenderingMode(this,TextRenderingMode.Grayscale);
            KeyboardNavigation.SetTabNavigation(this,KeyboardNavigationMode.Cycle);
            ShowPage(0);
        }

        public bool Edited {get{return page==2 && draft!=null && !draft.SequenceEqual(initial);}}
#if !RENDER_ONLY
        LocalPair pair;
        bool waitingForExit;
        public bool PairOpen {get{return pair!=null||lan!=null;}}
        void WaitingForExit()
        {
            if(waitingForExit || !PairOpen)return;
            waitingForExit=true;
            Popup("Waiting for the game",
                  "Wait for the game to eject any cards, then close any remaining game windows. "+
                  "The launcher will be available when the game closes.",192);
            if(!host.IsVisible){
                bool activate=host.ShowActivated;
                try {host.ShowActivated=false;host.Show();}
                finally {host.ShowActivated=activate;}
            }
        }
#else
        public bool PairOpen {get{return false;}}
#endif
        public void CloseRequest()
        {
            if(preview) return;
            if(PairOpen){CancelPair();return;}
            if(Edited) ConfirmLeave(()=>host.Close());
            else host.Close();
        }
        public void Escape()
        {
            if(PairOpen){CancelPair();return;}
            if(modal!=null) HidePopup();
            else Go(0);
        }
        void Go(int target)
        {
            if(target==page) return;
            if(Edited) ConfirmLeave(()=>ShowPage(target));
            else ShowPage(target);
        }
        void Guard(Action task)
        {
            try { task(); }
            catch(Exception e)
            {
                if(preview) throw;
                Notice("Could not complete this action", e.Message);
            }
        }
        public void ShowPage(int target)
        {
            Guard(()=>{
                page=target;
                resultFilter=-1;
                initial=store.Values(0);
                draft=(string[])initial.Clone();
                Redraw();
            });
        }
        void Redraw()
        {
            Children.Clear();
            suspended.Clear();
            modal=null;
            UI.Box(this,0,0,Width,Height,UI.Ink,"#303047",0).Background=UI.Fade("#131428","#090A12",52);
            Header();
            switch(page)
            {
                case 0: PlayPage(); break;
                case 1: Wallet(); break;
                case 2: Options(); break;
                case 3: Help(); break;
            }
        }
        void Header()
        {
            UI.Box(this,1,1,Width-2,77,"#0E0F1D",null,0);
            UI.Box(this,1,77,Width-2,1,UI.Line,null,0);
            UI.Mark(this,32,22);
            UI.Label(this,"CBR2",94,12,136,23,UI.White,UI.Display).IsHitTestVisible=false;
            UI.Label(this,"W O R L D",96,42,128,12,UI.Gold,UI.Bold).IsHitTestVisible=false;
            double x=235;
            var widths=new[]{126,162,183,120};
            var icons=new[]{"\uE768","\uE8C7","\uE713","\uE897"};
            for(int i=0;i<pages.Length;i++)
            {
                int id=i;
                bool on=i==page;
                UI.Btn(this,pages[i],()=>Go(id),x,15,widths[i],46,"Transparent",on?UI.Gold:UI.Text,"Transparent",16,icons[i]);
                if(on) UI.Box(this,x+16,74,widths[i]-32,3,UI.Gold,null,1);
                x+=widths[i]+5;
            }
            UI.Btn(this,"Quit   ×",()=>{if(!preview)CloseRequest();},1012,15,114,46,"Transparent",UI.Text,"Transparent",16);
        }

        static string Res(string v)
        {
            int idx=Array.IndexOf(resolutions,v);
            return idx<0?v:resLabels[idx];
        }
        static string CMode(string v)
        {
            int i;
            return int.TryParse(v,out i)&&i>=0&&i<crt.Length?crt[i]:"Unknown";
        }
        void Foot()
        {
            UI.Box(this,34,684,1092,1,UI.Line,null,0);
            UI.Symbol(this,"\uE7F4",36,704,16,UI.Muted);
            UI.Label(this,Res(initial[0])+(initial[6]=="2"?"   /   21:9   /   CRT ":initial[6]=="1"?"   /   16:9   /   CRT ":"    /    4:3    /    CRT ")+CMode(initial[1]),63,701,335,14,UI.Text,UI.Bold);
            UI.Symbol(this,"\uE767",388,704,15,UI.Muted);
            UI.Label(this,"Stereo    /    "+initial[5]+" %",414,701,210,14,UI.Text,UI.Bold);
            if(store.GyroEnabled)
                UI.Btn(this,"Gyro aim · "+store.GyroGain+" %",Gyro,584,693,194,36,
                    "#252038",UI.Violet,"#4D4767",14,"\uE7FC");
            UI.Label(this,"COBRA THE ARCADE     /     CBR2 VER. B",757,702,367,13,UI.Muted,UI.Bold)
                .TextAlignment=TextAlignment.Right;
        }
        static string UserPicture {
            get {
                var folder=Environment.GetEnvironmentVariable("SVEA_ARTWORK");
                if(string.IsNullOrEmpty(folder)) folder=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"Sveakungen Arcade","Artwork","cobra");
                return Path.Combine(folder,"launcher.png");
            }
        }
        static BitmapSource ReadPicture(string path){
            using(var f=File.OpenRead(path)){
                var image=BitmapFrame.Create(f,BitmapCreateOptions.IgnoreImageCache,BitmapCacheOption.OnLoad);
                image.Freeze();
                return image;
            }
        }
        static BitmapSource CurrentPicture(){
            try { if(File.Exists(UserPicture))return ReadPicture(UserPicture); }
            catch(Exception){ }
            return Environment.GetEnvironmentVariable("SVEA_HIDE_DEFAULTS")=="1"?null:Cover;
        }
        static string SettingsPicture { get {return Path.Combine(Path.GetDirectoryName(UserPicture),"settings.png");} }
        static BitmapSource OptionsPicture(){
            try { if(File.Exists(SettingsPicture))return ReadPicture(SettingsPicture); }
            catch(Exception){ }
            return CurrentPicture();
        }
        static void SetPicture(bool reset,bool settings=false){
            var dest=settings?SettingsPicture:UserPicture;
            if(reset){if(File.Exists(dest))File.Delete(dest);return;}
            var pick=new Microsoft.Win32.OpenFileDialog{Title=settings?"Choose settings artwork":"Choose launcher artwork",Filter="Pictures|*.png;*.jpg;*.jpeg;*.bmp"};
            if(pick.ShowDialog()!=true)return;
            var encoder=new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(ReadPicture(pick.FileName)));
            Directory.CreateDirectory(Path.GetDirectoryName(dest));
            var temp=dest+Guid.NewGuid().ToString("N");
            try{
                using(var fs=File.Create(temp))encoder.Save(fs);
                if(File.Exists(dest))File.Replace(temp,dest,null);
                else File.Move(temp,dest);
            }finally{if(File.Exists(temp))File.Delete(temp);}
        }

        void PlayPage()
        {
            var art=UI.Box(this,34,101,1092,415,"#060711",null,18);
            art.Background=new ImageBrush(CurrentPicture()){Stretch=Stretch.UniformToFill};
            var shade=UI.Box(this,34,101,580,415,UI.Ink,null,18);
            var fade=UI.Fade("#23213E","#00191637");
            fade.GradientStops.Add(new GradientStop(UI.Color("#F318172D").Color,.56));
            shade.Background=fade;
            UI.Box(this,34,101,1092,415,"Transparent","#3C365C",18);
            int id=store.Selected;
            var state=store.State(id);
            if(state==Storage.CardState.Saved && store.Inspect(id)==null)state=Storage.CardState.Error;
            UI.Label(this,"LOCAL PLAY",65,135,210,13,UI.Gold,UI.Bold);
            UI.Label(this,"Cobra The Arcade",62,156,386,36,UI.White,UI.Display);
            var card=UI.Btn(this,"",()=>Go(1),65,218,324,74,"#89101021",UI.White,"#514B6F");
            AutomationProperties.SetName(card,"Select player card, "+store.Names[id]);
            var label=UI.At(this,new Canvas{IsHitTestVisible=false},65,218,324,74);
            UI.Symbol(label,"\uE8C7",19,25,24,UI.Violet);
            string badge=state==Storage.CardState.New?"NEW CARD SLOT":state==Storage.CardState.Saved?
                "SAVED CARD":state==Storage.CardState.Error?"CHECK CARD FILE":"PLAYER CARD";
            UI.Label(label,badge,60,12,226,12,state==Storage.CardState.Saved?UI.Mint:
                state==Storage.CardState.Error?UI.Red:UI.Muted,UI.Bold);
            UI.Label(label,store.Names[id],60,30,216,19,UI.White,UI.Bold);
            UI.Symbol(label,"\uE76C",293,29,14,UI.Text);
            string instruction=state==Storage.CardState.None?"Press 5 twice at the title screen.\nProgress won’t be saved without a card.":
                state==Storage.CardState.New?"At the title screen, press 5 twice.\nChoose NO (Have no card).\nAt Purchase, press 5 twice more.":
                state==Storage.CardState.Saved?"Press 5 twice at the title screen.\nYour saved card loads automatically.":
                "This card file can’t be used.\nChoose another card or play without one.";
            UI.Label(this,instruction,66,state==Storage.CardState.New?301:311,339,16,state==Storage.CardState.Error?UI.Red:UI.Text,UI.Font,22);
            var play=UI.ActionButton(this,"Play Solo",()=>Launch(false),65,381,324,57,"\uE768");
            play.IsEnabled=state!=Storage.CardState.Error;
            UI.Btn(this,"Two Players",PairInstructions,65,448,162,47,"#2C2847",UI.White,"#615887",16,"\uE716");
            UI.Btn(this,"Practice",Practice,237,448,152,47,"#24233C",UI.White,"#524D72",16,"\uE7C1");
            UI.Label(this,"Quick Guide",35,540,305,21,UI.White,UI.Bold);
            UI.Btn(this,"Artwork",()=>Guard(()=>{SetPicture(false);art.Background=new ImageBrush(CurrentPicture()){Stretch=Stretch.UniformToFill};}),396,535,140,32,"#201F36","#DED5FA","#494463",14);
            UI.Btn(this,"Reset art",()=>Guard(()=>{SetPicture(true);art.Background=new ImageBrush(CurrentPicture()){Stretch=Stretch.UniformToFill};}),548,535,144,32,"#201F36","#DED5FA","#494463",14);
            var coffee=UI.Btn(this,"\u2615  Buy me a coffee",()=>Guard(()=>{
                System.Diagnostics.Process.Start(new System.Diagnostics.ProcessStartInfo(
                    "https://ko-fi.com/sveakungen"){UseShellExecute=true});
            }),724,535,184,32,"#201F36","#DED5FA","#494463",14);
            coffee.ToolTip="Support this project on Ko-fi";
            UI.Btn(this,"All controls",()=>Go(3),930,531,195,40,"Transparent",UI.Violet,"Transparent",15,"\uE8A7");
            var items=new[]{"5 × 2","Enter","Left click","Hold right button","Esc"};
            var actions=new[]{"Insert coins","Start","Shoot","Leave cover","Pause"};
            var left=new[]{34,235,427,657,943};
            var span=new[]{70,77,120,156,60};
            for(int i=0;i<items.Length;i++)
            {
                int x=left[i];
                UI.Box(this,x,597,span[i],44,"#1E2138","#434961",8);
                UI.Label(this,items[i],x,607,span[i],16,UI.White,UI.Bold).TextAlignment=TextAlignment.Center;
                UI.Label(this,actions[i],x+span[i]+12,607,137,16,UI.Text,UI.Bold);
            }
            Foot();
        }

        void Title(string title,string subtitle)
        {
            UI.Label(this,title,34,98,732,33,UI.White,UI.Display);
            UI.Label(this,subtitle,36,149,1060,16,UI.Text);
        }
        void Wallet()
        {
            Title("Player Cards","Select a card to use it. The launcher remembers your choice between sessions.");
            UI.Btn(this,"Import",Import,794,106,148,46,UI.Panel2,UI.White,UI.Line,15,"\uE8B5");
            UI.ActionButton(this,"New Card",()=>NamePrompt(null,false),956,106,170,46,"\uE710");
            UI.Box(this,34,192,370,467,UI.Panel,UI.Line,14);
            UI.Label(this,"CARD WALLET",55,211,240,13,UI.Muted,UI.Bold);
            UI.Label(this,(store.Names.Count-1)+" / 99",292,210,90,14,UI.Text,UI.Bold).TextAlignment=TextAlignment.Right;
            var list=new StackPanel();
            var scroll=UI.At(this,new ScrollViewer{Content=list,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,
                                HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled},45,245,350,400);
            int k=0,pos=0;
            foreach(var pair in store.Names)
            {
                int id=pair.Key;
                bool selected=id==store.Selected;
                if(selected)pos=k;
                var state=store.State(id);
                if(state==Storage.CardState.Saved && store.Inspect(id)==null)state=Storage.CardState.Error;
                var tile=new Canvas{Width=324,Height=73,Margin=new Thickness(0,0,0,7),HorizontalAlignment=HorizontalAlignment.Left};
                var b=UI.Btn(tile,"",()=>Guard(()=>{store.Select(id);WalletRefresh();}),0,0,324,73,
                         selected?"#332E4A":"Transparent",UI.White,selected?UI.Gold:"Transparent");
                AutomationProperties.SetName(b,pair.Value+(selected?", selected":""));
                var body=UI.At(tile,new Canvas{IsHitTestVisible=false},0,0,324,73);
                UI.Box(body,15,16,40,40,selected?"#564435":"#272B44",null,9);
                if(id==0) UI.Symbol(body,"\uE711",27,28,16,selected?UI.Gold:UI.Muted);
                else UI.Label(body,id.ToString("00"),15,24,40,17,selected?UI.Gold:UI.Violet,UI.Bold)
                        .TextAlignment=TextAlignment.Center;
                UI.Label(body,pair.Value,68,11,205,17,selected?UI.Gold:UI.White,UI.Bold).ToolTip=pair.Value;
                string status=state==Storage.CardState.None?"No saves":
                    state==Storage.CardState.New?"New · Create in game":
                    state==Storage.CardState.Error?"Check file":"Saved · "+Storage.Key(id)+".cbr";
                UI.Label(body,status,68,36,225,14,state==Storage.CardState.Error?UI.Red:UI.Text);
                if(selected)UI.Symbol(body,"\uE73E",290,27,17,UI.Gold);
                list.Children.Add(tile);k++;
            }
            scroll.ScrollToVerticalOffset(Math.Max(0,pos-3)*80);
            CardPanel(store.Selected);
            Foot();
        }
        void WalletRefresh()
        {
            page=1;Redraw();
        }
        void CardPanel(int id)
        {
            UI.Box(this,426,192,700,467,UI.Panel,UI.Line,14);
            var state=store.State(id);
            Track track=store.Inspect(id);
            bool none=id==0, saved=track!=null;
            var chip=UI.Box(this,452,216,351,187,"Transparent",none?"#485278":"#726499",15);
            chip.Background=none?UI.Fade("#292F45","#171927",60):UI.Fade("#664CA7","#262248",48);
            UI.Stars(this,458,223,337,169,121);
            UI.Mark(this,474,237);
            UI.Label(this,"CBR2 WORLD",540,242,175,16,UI.White,UI.Display);
            UI.Label(this,none?"—":"# "+id.ToString("00"),701,242,77,16,UI.Gold,UI.Bold).TextAlignment=TextAlignment.Right;
            UI.Label(this,store.Names[id],473,305,309,24,UI.White,UI.Display).ToolTip=store.Names[id];
            UI.Label(this,none?"NO CARD":saved?"SAVED CARD":
                    state==Storage.CardState.New?"NEW CARD SLOT":"FILE ERROR",475,352,300,13,UI.Gold,UI.Bold);
            if(track!=null)
            {
                string[] titles={"In-game name","Game mode","Uses","Psycho Points","Saved"};
                string[] values={track.Player,track.Mode,track.Uses,Num(track.Points),
                    File.GetLastWriteTime(store.FileFor(id)).ToString("yyyy-MM-dd")};
                for(int i=0;i<titles.Length;i++)
                {
                    UI.Label(this,titles[i],827,225+36*i,135,15,UI.Muted);
                    UI.Label(this,values[i],958,224+36*i,142,16,UI.White,UI.Bold).TextAlignment=TextAlignment.Right;
                }
                UI.Label(this,"Personal best",453,425,146,18,UI.White,UI.Bold);
                for(int n=0;n<3;n++)
                {
                    int filter=n-1;
                    bool active=filter==resultFilter;
                    UI.Btn(this,new[]{"Both","Cobra","Lady"}[n],()=>Filter(filter),
                        605+n*83,419,77,36,active?"#453D63":"#252940",active?UI.Gold:UI.Text,
                        active?"#B59B66":UI.Line,14);
                }
                UI.Label(this,"✓  Cleared in this mode",869,428,230,14,UI.Mint,UI.Bold).TextAlignment=TextAlignment.Right;
                UI.Box(this,453,460,647,1,UI.Line,null,0);
                var heading=resultFilter<0?new[]{"Cobra","Lady"}:new[]{"Score",track.Mode};
                for(int p=0;p<2;p++)UI.Label(this,heading[p],454,497+p*32,97,16,UI.White,UI.Bold);
                for(int s=0;s<5;s++)
                {
                    int x=542+s*113;
                    UI.Label(this,"Story "+(s+1),x,467,105,14,UI.Muted,UI.Bold).TextAlignment=TextAlignment.Right;
                    for(int row=0;row<2;row++)
                    {
                        int p=resultFilter<0?row:resultFilter;
                        bool won=track.Clear(p,s);
                        string record=track.Score(p,s)==0?"—":Num(track.Score(p,s));
                        if(resultFilter<0 && won)record="✓ "+record;
                        if(resultFilter>=0 && row==1)record=won?"✓ Clear":"Not cleared";
                        UI.Label(this,record,x,498+row*32,105,15,won?UI.Mint:UI.Text,UI.Bold).TextAlignment=TextAlignment.Right;
                    }
                }
            }
            else
            {
                UI.Label(this,none?"Play without a card":state==Storage.CardState.Saved?"Unknown card data":state==Storage.CardState.New?"New card slot":"Check your card",
                    827,230,273,21,UI.White,UI.Bold);
                var desc=none?"You can play without a card. Your progress will be lost when you quit.":
                    state==Storage.CardState.New?"This slot is empty. The game creates the card file the first time it saves.":
                    state==Storage.CardState.Saved?"The file size is correct, but CBR2 could not verify the card. Select another card or import a backup.":
                    "The card file must be writable and exactly 69 bytes. If it is damaged, select another file.";
                UI.Label(this,desc,828,273,267,16,UI.Text,UI.Font,23);
                UI.Label(this,none?"How to save your progress":state!=Storage.CardState.New?"Restore a backup":"Create your card in the game",
                    454,429,634,19,UI.White,UI.Bold);
                var how=none?"Select New Card and name the slot. Start a solo game, then use virtual credits to buy a Psycho-Gun Card.":
                    state!=Storage.CardState.New?"Choose Backups to restore an earlier version, or import your own copy. Each copy gets a new slot so the original stays intact.":
                    "Press 5 twice at the title screen. Choose NO (Have no card), then press 5 twice more at Purchase. Enter your in-game name and select OK. Wait for card ejection after Game Over.";
                UI.Label(this,how,454,465,642,16,UI.Text,UI.Font,24);
            }
            UI.Box(this,453,571,647,1,UI.Line,null,0);
            if(!none)
            {
                UI.Btn(this,"Rename",()=>NamePrompt(null,true),453,589,129,47,UI.Panel2,UI.White,UI.Line,15,"\uE70F");
                UI.Btn(this,"Backups",()=>Guard(()=>Copies()),593,589,190,47,UI.Panel2,UI.White,UI.Line,15,"\uE74E")
                    .IsEnabled=saved || store.HasCopies(id);
                if(track!=null) UI.Btn(this,"Levels",()=>Levels(track),794,589,122,47,UI.Panel2,UI.White,UI.Line,15,"\uE9D2");
            }
            else UI.Label(this,"You can change cards before you play again.",453,600,359,16,UI.Text);
            UI.ActionButton(this,"Back to Play",()=>Go(0),929,589,170,47,"\uE72A");
        }
        public void Filter(int filter)
        {
            resultFilter=filter;
            WalletRefresh();
        }
        public void Levels(Track card)
        {
            var c=Popup("Upgrades",Num(card.Points)+" Psycho Points    /    "+card.Plays+
                        (card.Plays==1?" game":" games"),390);
            for(int i=0;i<3;i++)
            {
                int y=121+i*48;
                int value=card.Upgrade(i);
                UI.Label(c,new[]{"Power","Max Lock","Hit Scan"}[i],30,y-5,128,17,UI.White,UI.Bold);
                for(int j=0;j<5;j++)UI.Box(c,163+53*j,y,47,16,j<value?UI.Gold:"#383D57",null,4);
                UI.Label(c,value+" / 5",444,y-6,64,16,UI.Text,UI.Bold).TextAlignment=TextAlignment.Right;
            }
            string note=card.Remaining<0?"All upgrades complete.":card.Remaining==0?
                "You have enough points for the next level.":Num(card.Remaining)+" points to the next upgrade.";
            UI.Label(c,note,30,264,480,16,UI.Text,UI.Font,23);
            UI.ActionButton(c,"Back",HidePopup,353,316,156,46);
        }
        static string Num(int amount)
        {
            return amount.ToString("N0",CultureInfo.GetCultureInfo("en-US"));
        }

        public void Copies(string created=null)
        {
            int id=store.Selected;
            var files=store.Copies(id);
            var c=Popup("Backups","Restoring a backup creates a new slot. Your current card stays intact.",530,718);
            UI.Label(c,store.Names[id],31,128,430,19,UI.White,UI.Bold);
            UI.ActionButton(c,"Back up now",()=>Guard(()=>Copies(store.Backup(id))),
                510,112,178,46,"\uE74E").IsEnabled=store.Inspect(id)!=null;
            var stack=new StackPanel();
            UI.At(c,new ScrollViewer{Content=stack,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,
                                    HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled},30,178,658,261);
            if(files.Length==0)
            {
                UI.Box(c,30,178,658,258,UI.Panel,UI.Line,12);
                UI.Label(c,"No backups yet",43,261,631,19,UI.White,UI.Bold).TextAlignment=TextAlignment.Center;
                UI.Label(c,"Select Back up now to save a copy of this card.",
                    43,301,631,16,UI.Text).TextAlignment=TextAlignment.Center;
            }
            foreach(string path in files)
            {
                var file=path;
                var backup=store.InspectFile(file);
                bool previous=file.EndsWith(".bak",StringComparison.OrdinalIgnoreCase);
                bool auto=previous || Path.GetFileName(file).Contains("-auto-");
                string stamp=File.GetLastWriteTime(file).ToString("yyyy-MM-dd   HH:mm:ss",CultureInfo.InvariantCulture);
                var row=new Canvas{Width=633,Height=78,HorizontalAlignment=HorizontalAlignment.Left,
                    Margin=new Thickness(0,0,0,8),ToolTip=Path.GetFileName(file)};
                UI.Box(row,0,0,633,78,UI.Panel,created==file?UI.Gold:UI.Line,10);
                UI.Label(row,stamp,16,13,213,16,UI.White,UI.Bold);
                UI.Label(row,previous?"Previous save":auto?"Automatic":"Manual",16,39,180,14,auto?UI.Violet:UI.Muted,UI.Bold);
                UI.Label(row,backup==null?"Invalid card file":backup.Player+"   /   "+backup.Mode,
                        223,13,249,16,backup==null?UI.Red:UI.White,UI.Bold);
                if(backup!=null) UI.Label(row,Num(backup.Points)+" Psycho Points · "+backup.Uses,
                        223,39,260,14,UI.Text);
                UI.Btn(row,"Restore",()=>Guard(()=>NamePrompt(file,false,true)),
                    489,17,128,43,UI.Panel2,UI.White,UI.Line,15,"\uE72C").IsEnabled=backup!=null;
                stack.Children.Add(row);
            }
            UI.Label(c,created==null?"20 auto versions per card. Manual copies stay.":"Backup saved in cards\\backup.",
                31,466,449,15,created==null?UI.Muted:UI.Mint,UI.Bold);
            UI.Btn(c,"Back",HidePopup,545,452,143,45);
        }
        void Import()
        {
            if(preview)return;
            Guard(()=>{
                string copies=store.BackupFolder;
                var pick=new OpenFileDialog{Title="Import a Cobra card",Filter="Cobra card (69 bytes)|*.cbr;*.cbr.bak",
                    InitialDirectory=Directory.Exists(copies)?copies:store.Root,CheckFileExists=true,Multiselect=false};
                if(pick.ShowDialog(host)==true)NamePrompt(pick.FileName,false);
            });
        }
        public void NamePrompt(string file,bool rename,bool restore=false)
        {
            int id=store.Selected;
            var card=file==null?null:store.InspectFile(file);
            if(file!=null && card==null)
                throw new IOException("Choose a 69-byte CBR2 card file with a valid checksum.");
            var c=Popup(restore?"Restore as a new card":rename?"Rename card slot":file==null?"New player card":"Import player card",
                card==null?"This name is for your wallet only. Choose your player name in the game.":
                "Name the local copy of "+card.Player+". The original card and backup will be kept.",305);
            string initialName=rename?store.Names[id]:file==null?"":restore?
                new string(store.Names[id].Take(16).ToArray())+" · Copy":card.Player;
            var input=UI.At(c,new TextBox{FontSize=19,FontFamily=new FontFamily(UI.Bold),Background=UI.Color(UI.Ink),
                Foreground=UI.Color(UI.White),BorderBrush=UI.Color(UI.Violet),Padding=new Thickness(12,7,10,7),
                CaretBrush=UI.Color(UI.Gold),MaxLength=24,Text=initialName.Substring(0,Math.Min(24,initialName.Length))},29,133,482,47);
            AutomationProperties.SetName(input,"Card slot name");
            UI.Label(c,file==null?"Up to 24 characters":card.Mode+" · "+Num(card.Points)+" Psycho Points · "+card.Uses,
                30,190,476,14,UI.Muted);
            Action save=()=>Guard(()=>{
                if(rename)store.Rename(id,input.Text);
                else store.Add(input.Text,file);
                WalletRefresh();
            });
            UI.Btn(c,"Cancel",()=>Guard(()=>{if(restore)Copies();else HidePopup();}),179,232,140,46);
            var ok=UI.ActionButton(c,restore?"Restore":rename?"Save":file==null?"Create and select":"Import",save,331,232,180,46);
            ok.IsEnabled=!String.IsNullOrWhiteSpace(input.Text);
            input.TextChanged+=delegate{ok.IsEnabled=!String.IsNullOrWhiteSpace(input.Text);};
            input.KeyDown+=(s,e)=>{if(e.Key==Key.Enter && ok.IsEnabled){e.Handled=true;save();}};
            if(!preview) {input.Focus();input.SelectAll();}
        }

        void Choose(string title,int index,string[] values,string[] labels,int x,int y,int width)
        {
            UI.Label(this,title,x,y,width,15,UI.Text,UI.Bold);
            double span=(width-6.0*(values.Length-1))/values.Length;
            for(int i=0;i<values.Length;i++)
            {
                string v=values[i];
                bool active=draft[index]==v;
                string heading=labels[i];
                var b=UI.Btn(this,heading,()=>{
                    draft[index]=v;
                    Redraw();
                },x+(span+6)*i,y+24,span,34,active?"#453D63":"#1E2138",
                  active?UI.Gold:UI.Text,active?"#B59B66":UI.Line,15);
                if(index==10)b.ToolTip=v=="0"?"Experimental. No output cap. May increase GPU load and latency.":v=="60"?"Native arcade timing.":"Generated frames for solo play. Game logic stays at 60 Hz.";
                if(index==11)b.ToolTip="Poll aim and trigger more often and limit the render queue.";
                AutomationProperties.SetName(b,title+", "+heading+(active?", selected":""));
            }
        }
        void Options()
        {
            var banner=UI.Box(this,34,91,1092,88,UI.Ink,UI.Line,12);
            banner.Background=new ImageBrush(OptionsPicture()){Stretch=Stretch.UniformToFill};
            UI.Box(this,34,91,1092,88,UI.Ink,UI.Line,12).Background=UI.Fade("#EB161529","#60161529",0);
            UI.Label(this,"Settings",51,99,192,28,UI.White,UI.Display);
            UI.Label(this,"Solo play uses generated frames above 60 FPS. Unlimited is experimental. VSync may cap output.",52,145,1050,15,UI.White,UI.Font);
            UI.Btn(this,"Settings art",()=>Guard(()=>{SetPicture(false,true);banner.Background=new ImageBrush(OptionsPicture()){Stretch=Stretch.UniformToFill};}),308,603,110,52,UI.Panel2,UI.White,UI.Line,14);
            UI.Btn(this,"Reset art",()=>Guard(()=>{SetPicture(true,true);banner.Background=new ImageBrush(OptionsPicture()){Stretch=Stretch.UniformToFill};}),426,603,110,52,UI.Panel2,UI.White,UI.Line,14);
            UI.Btn(this,"Player options",PlayerOptions,246,106,239,46,UI.Panel2,UI.White,UI.Line,15,"\uE77B");
            UI.Btn(this,"Service keys",Cabinet,497,106,200,46,
                UI.Panel2,UI.White,UI.Line,15,"\uE765").ToolTip="Test, Service and Enter for solo play.";
            UI.Btn(this,"MAME / HOTR   ·   "+(store.OutputsEnabled?"On":"Off"),Outputs,709,106,197,46,
                UI.Panel2,store.OutputsEnabled?UI.Gold:UI.White,UI.Line,15)
                .ToolTip="Send game events to a compatible recoil application.";
            UI.Btn(this,"Gyro aim   ·   "+(store.GyroEnabled?"On":"Off"),Gyro,918,106,208,46,
                UI.Panel2,store.GyroEnabled?UI.Gold:UI.White,UI.Line,15,"\uE7FC");
            UI.Box(this,34,187,655,404,UI.Panel,UI.Line);
            UI.Box(this,709,187,417,404,UI.Panel,UI.Line);
            Choose("Resolution",0,resolutions,resLabels,53,196,617);
            Choose("CRT filter",1,new[]{"0","1","2","3","4","5","6"},crt,53,261,617);
            Choose("Anti-aliasing",2,new[]{"0","1"},new[]{"Off","FXAA"},53,326,281);
            Choose("Vertical sync",4,new[]{"0","1"},new[]{"Off","On"},356,326,314);
            Choose("Anisotropic filtering",3,new[]{"0","2","4","8","16"},new[]{"Off","2×","4×","8×","16×"},53,391,307);
            Choose("P1 cursor and crosshair",9,new[]{"0","1"},new[]{"Show","Hide"},386,391,284);
            Choose("Aspect ratio (21:9 gameplay is experimental)",6,new[]{"0","1","2"},new[]{"4:3 Original","16:9 Safe","21:9 Solo"},53,456,369);
            Choose("HD HUD",7,new[]{"0","1"},new[]{"Off","On"},439,456,231);

            Choose("Frame rate limit (FPS)",10,new[]{"60","90","120","144","0"},new[]{"60","90","120","144","Unlimited"},53,521,410);
            Choose("Low Latency Mode",11,new[]{"0","1"},new[]{"Off","On"},484,521,186);
            Choose("Window mode",8,new[]{"2","0","1"},new[]{"Window","Borderless","Fullscreen"},734,207,367);
            UI.Label(this,"Volume",734,279,145,16,UI.White,UI.Bold);
            int level;
            if(!int.TryParse(draft[5],out level)||level<0||level>400)level=75;
            var volume=UI.Label(this,level+" %",995,277,105,18,UI.Gold,UI.Bold);
            volume.TextAlignment=TextAlignment.Right;
            var slider=UI.At(this,new Slider{Minimum=0, Maximum=Math.Max(100,level), SmallChange=1, LargeChange=5,
               TickFrequency=1,IsSnapToTickEnabled=true, Value=level, IsMoveToPointEnabled=true,
               ToolTip="Adjust the game volume only."},731,299,372,26);
            AutomationProperties.SetName(slider,"Game volume");
            UI.Label(this,"Stereo · 48 kHz",864,280,130,14,UI.Muted);
            UI.Box(this,734,330,366,1,UI.Line,null,0);
            Choose("Voices (English subtitles)",20,new[]{"0","1"},new[]{"English","Japanese"},734,336,367);
            for(int i=1;i<=3;i++)
            {
                int id=i;
                var profile=store.Values(id);
                int y=413+(i-1)*56;
                UI.Label(this,"Profile "+id,734,y-2,160,16,UI.Text,UI.Bold);
                UI.Label(this,profile==null?"Empty":Res(profile[0])+" · "+CMode(profile[1])+" · "+profile[5]+" %",
                        734,y+21,191,13,UI.Muted);
                UI.Btn(this,"Load",()=>{draft=profile; Redraw();},925,y,82,39,UI.Panel2,UI.White,UI.Line,14)
                    .IsEnabled=profile!=null;
                UI.Btn(this,"Save",()=>Guard(()=>{
                    if(profile==null){store.Save(id,draft); Redraw();return;}
                    var c=Popup("Replace profile "+id+"?","This will overwrite the profile with your current settings.");
                    UI.Btn(c,"Cancel",HidePopup,202,165,143,45);
                    UI.ActionButton(c,"Replace",()=>Guard(()=>{store.Save(id,draft); Redraw();}),357,165,153,45);
                }),1017,y,83,39,UI.Panel2,UI.White,UI.Line,14);
            }
            UI.Btn(this,"Arcade setup",()=>Guard(()=>{
                if(PairOpen)throw new IOException("Close the two-player session first.");
                Arcade.Open(host,store,draft);store.Reload();initial=store.Values(0);Redraw();
            }),544,603,175,52,UI.Panel2,UI.Gold,UI.Line,16).ToolTip="Graphics presets, light guns, recoil tests, cabinet mode and card history";
            var message=UI.Label(this,Edited?"Unsaved changes":"Your settings are saved in cobra.ini.",36,619,268,13,
                                Edited?UI.Gold:UI.Muted,UI.Bold);
            var reset=UI.Btn(this,"Undo",()=>ShowPage(2),731,603,139,52);
            var save=UI.ActionButton(this,"Save settings",()=>Guard(()=>{
                store.Save(0,draft);ShowPage(2);
                Notice("Settings saved","Your changes will take effect the next time you start the game.");
            }),884,603,242,52,"\uE74E");
            reset.IsEnabled=save.IsEnabled=Edited;
            slider.ValueChanged+=(s,e)=>{
                draft[5]=((int)Math.Round(e.NewValue)).ToString(CultureInfo.InvariantCulture);
                volume.Text=draft[5]+" %";
                message.Text=Edited?"Unsaved changes":"Your settings are saved in cobra.ini.";
                message.Foreground=UI.Color(Edited?UI.Gold:UI.Muted);
                reset.IsEnabled=save.IsEnabled=Edited;
            };
            Foot();
        }

        public void Cabinet(){CabinetEditor(store.CabinetKeys());}
        void CabinetEditor(int[] keys)
        {
            var c=Popup("Arcade service keys",
                "Solo play only. Choose a key for each switch. Selecting an assigned key swaps the two controls.",465,736);
            string[] labels={"Test menu","Service","Enter / Confirm"};
            for(int i=0;i<3;i++){
                int row=i, y=116+row*53;
                UI.Label(c,labels[row],32,y+8,174,17,UI.White,UI.Bold);
                for(int j=0;j<Storage.CabinetChoices.Length;j++){
                    int k=Storage.CabinetChoices[j];
                    bool active=keys[row]==k;
                    var button=UI.Btn(c,"F"+k,()=>{
                        int prev=Array.IndexOf(keys,k);
                        if(prev>=0) keys[prev]=keys[row];
                        keys[row]=k;
                        CabinetEditor(keys);
                    },207+72*j,y,65,39,active?"#453D63":"#242940",active?UI.Gold:UI.Text,active?"#B59B66":UI.Line,16);
                    AutomationProperties.SetName(button,labels[i]+" F"+k);
                    button.ToolTip=labels[i]+(active?" (current selection)":"");
                }
            }
            UI.Box(c,29,281,678,91,UI.Panel,UI.Line);
            UI.Label(c,"F"+keys[0]+" opens and closes Test Mode. Use ↑ / ↓ to navigate and F"+keys[2]+" to confirm.",46,292,646,16,UI.Gold,UI.Bold);
            UI.Label(c,"Use F"+keys[1]+" for the cabinet service switch. Confirm changes and select EXIT to save. Closing Test Mode restarts the game.",46,320,640,15,UI.Text,UI.Font,20);
            UI.Btn(c,"Defaults",()=>CabinetEditor(new[]{2,3,4}),29,391,140,46);
            UI.Btn(c,"Cancel",HidePopup,385,391,140,46);
            UI.ActionButton(c,"Save keys",()=>Guard(()=>{store.SaveCabinet(keys);HidePopup();}),538,391,169,46);
        }
        public void Outputs()
        {
            bool enabled=store.OutputsEnabled;
            var c=Popup("MAME / HOTR recoil   ·   "+(enabled?"On":"Off"),
                "When recoil is on, the game sends MAME events to compatible apps on this PC. "+
                "This setting applies to all profiles from the next game launch.",240);
            UI.Btn(c,"Cancel",HidePopup,202,165,143,45);
            UI.ActionButton(c,enabled?"Turn off":"Turn on",()=>Guard(()=>{
                store.SaveOutputs(!enabled);
                Redraw();
            }),357,165,153,45);
        }

        public void Gyro()
        {
            bool enabled=store.GyroEnabled;
            int gain=store.GyroGain;
            var c=Popup("Gyro aim  ·  Experimental",
                "Gyro aim requires a controller with a built-in gyroscope. It has not yet been tested on a physical controller.",490);
            UI.Label(c,"Enable gyro aim",30,146,224,17,UI.White,UI.Bold);
            Action<bool> toggle=null;
            var off=UI.Btn(c,"Off",()=>toggle(false),300,136,100,43);
            var on=UI.Btn(c,"On",()=>toggle(true),410,136,100,43);
            UI.Label(c,"Sensitivity",30,201,240,17,UI.White,UI.Bold);
            var level=UI.Label(c,gain+" %",387,197,122,20,UI.Gold,UI.Bold);
            level.TextAlignment=TextAlignment.Right;
            var slider=UI.At(c,new Slider{Minimum=25, Maximum=300, Value=gain, TickFrequency=1, SmallChange=1,
                LargeChange=10, IsSnapToTickEnabled=true,IsMoveToPointEnabled=true},27,241,485,26);
            AutomationProperties.SetName(slider,"Gyro sensitivity in percent");
            UI.Label(c,"25 %",30,269,80,14,UI.Muted);
            UI.Label(c,"300 %",431,269,79,14,UI.Muted).TextAlignment=TextAlignment.Right;
            var reset=UI.Btn(c,"Reset to 100%",()=>slider.Value=100,178,265,185,31,
                             "Transparent",UI.Violet,"Transparent",14);
            UI.Box(c,30,309,480,1,UI.Line,null,0);
            UI.Label(c,"Select Automatic in the game. In Input Test, hold the controller still and press F5 or L3 to calibrate. Press R3 to recenter. Calibration lasts until you close the game.",
                30,325,480,15,UI.Text,UI.Font,22);
            UI.Btn(c,"Cancel",HidePopup,174,418,135,46);
            var save=UI.ActionButton(c,"Save gyro settings",()=>Guard(()=>{
                store.SaveGyro(enabled,gain);
                Redraw();
            }),321,418,189,46);
            toggle=value=>{
                enabled=value;
                foreach(var button in new[]{on,off})
                {
                    bool active=(button==on)==enabled;
                    button.Foreground=UI.Color(active?UI.Gold:UI.Text);
                    button.Background=UI.Color(active?"#453D63":"#252940");
                    button.BorderBrush=UI.Color(active?"#B59B66":UI.Line);
                }
                slider.IsEnabled=enabled;
                slider.Opacity=enabled?1:.5;
                level.Foreground=UI.Color(enabled?UI.Gold:UI.Muted);
                reset.IsEnabled=enabled && gain!=100;
                save.IsEnabled=enabled!=store.GyroEnabled || gain!=store.GyroGain;
            };
            slider.ValueChanged+=(s,e)=>{gain=(int)Math.Round(e.NewValue);level.Text=gain+" %";toggle(enabled);};
            toggle(enabled);
        }

        void Help()
        {
            Title("How to Play","These are the default controls. The screen stays black until the Namco logo appears.");
            UI.Btn(this,"Local updates",Updates,692,106,214,46,UI.Panel2,UI.White,UI.Line,15,"\uE895");
            UI.Btn(this,"Service keys",Cabinet,918,106,208,46,
                UI.Panel2,UI.White,UI.Line,15,"\uE765");
            UI.Box(this,34,192,508,467,UI.Panel,UI.Line);
            UI.Label(this,"Mouse and keyboard",59,210,448,21,UI.White,UI.Bold);
            var keys=new[]{"5","Enter","Mouse","Left button","Right button","Release right button","Esc","F6","F11  /  F12","Alt + F4"};
            var uses=new[]{"Insert one virtual coin","Start","Aim and select menu items","Shoot or confirm","Hold to leave cover","Take cover and reload","Pause or resume","Reinsert the ejected card","Fullscreen  /  Screenshot","Quit the game"};
            for(int i=0;i<keys.Length;i++)
            {
                int y=251+i*39;
                UI.Box(this,60,y,164,33,"#23263F","#383C5B",6);
                UI.Label(this,keys[i],60,y+5,164,15,UI.Gold,UI.Bold).TextAlignment=TextAlignment.Center;
                UI.Label(this,uses[i],238,y+5,289,16,UI.Text);
            }
            UI.Box(this,562,192,564,467,UI.Panel,UI.Line);
            var title=new[]{"Get started","Psycho-Shot","Create a Psycho-Gun Card","Save and resume"};
            var copy=new[]{
                "Press 5 twice on the top number row. Use the mouse to choose Normal Mode and Cobra. Wait for ACTION.",
                "Hold both mouse buttons. Aim at enemies and release the left button when the rings turn orange.",
                "New Card reserves a slot. Press 5 twice to start, then choose NO (Have no card). At Purchase, press 5 twice more. Enter your name and select OK. No real money is involved.",
                "After Game Over, wait for the card to eject. Press F6 to reinsert it. Next time, press 5 twice at the title screen to load your selected card."};
            var tops=new[]{209,308,407,525};
            for(int i=0;i<title.Length;i++)
            {
                UI.Label(this,"0"+(i+1),589,tops[i]+2,40,15,UI.Gold,UI.Bold);
                UI.Label(this,title[i],628,tops[i]-2,463,19,UI.White,UI.Bold);
                UI.Label(this,copy[i],628,tops[i]+28,466,15,UI.Text,UI.Font,21);
            }
            Foot();
        }

        Canvas Popup(string title,string text,int height=239,int width=540)
        {
            HidePopup();
            foreach(UIElement el in Children) if(el.IsEnabled){suspended.Add(el);el.IsEnabled=false;}
            modal=UI.At(this,new Canvas{Background=UI.Color("#C0050611")},0,0,Width,Height);
            KeyboardNavigation.SetTabNavigation(modal,KeyboardNavigationMode.Cycle);
            var c=UI.At(modal,new Canvas(),(Width-width)/2,(Height-height)/2,width,height);
            UI.Box(c,0,0,width,height,"#1C1F36","#575976",16);
            UI.Label(c,title,29,23,width-58,24,UI.White,UI.Bold);
            UI.Label(c,text,30,68,width-60,16,UI.Text,UI.Font,22);
            return c;
        }
        void HidePopup()
        {
            if(modal==null)return;
            Children.Remove(modal);modal=null;
            foreach(UIElement el in suspended)el.IsEnabled=true;
            suspended.Clear();
        }
        void Notice(string title,string text)
        {
            var c=Popup(title,text,276);
            UI.ActionButton(c,"OK",HidePopup,354,205,156,45);
        }
        void ConfirmLeave(Action after)
        {
            var c=Popup("Save changes?","You have unsaved changes to your settings.");
            UI.Btn(c,"Cancel",HidePopup,29,162,130,46);
            UI.Btn(c,"Discard changes",()=>{draft=initial;HidePopup();after();},170,162,205,46);
            UI.ActionButton(c,"Save",()=>Guard(()=>{
                store.Save(0,draft);initial=draft;HidePopup();after();
            }),385,162,126,46);
        }
        public void Practice()
        {
            var c=Popup("Practice   ·   Select a story",
                "Start any story as Cobra or Lady.\nYou have the usual number of lives and can use Continue.",404,620);
            UI.Box(c,30,133,560,107,"#131529","#383953",10);
            UI.Label(c,"1.   Press 5 twice at the title screen.\n"+
                       "2.   Select End on the card screen, then choose Cobra or Lady.\n"+
                       "3.   Aim at Story 1–5 and click to start.",
                       48,147,529,16,UI.White,UI.Bold,25);
            UI.Label(c,"The temporary PRC card unlocks all five stories.\nYour own cards stay intact. The practice card disappears when you quit.",
                       31,255,559,15,UI.Mint,UI.Font,22);
            UI.Btn(c,"Cancel",HidePopup,199,334,146,46);
            UI.ActionButton(c,"Start Practice",()=>{HidePopup();Launch(true);},356,334,234,46,"\uE768");
        }
        bool pairHd, pairSound;
        string pairSplit="";
        public void PairInstructions()
        {
            pairHd=false;pairSound=false;pairSplit=store.SplitMode;
#if RENDER_ONLY
            PairDialog(new[]{new LocalPair.Screen(IntPtr.Zero,new Int32Rect(0,0,1920,1040))},0,0);
#else
            Guard(()=>PairDialog(LocalPair.Screens(host),0,0));
#endif
        }
        // Per-session choices stay in the pair dialogs. Neither the solo selection
        // nor the on-disk card index changes when the seats are switched.
        public void ChoosePairCards(LocalPair.Screen[] screens,int choice,int second,SeatCards original)
        {
            var available=store.Names.Keys.OrderBy(i=>i).Select(i=>store.Seat(i)).Where(p=>p!=null).ToArray();
            bool enough=available.Length>1 && available.Any(p=>!p.SameAs(available[0]));
            var selected=new SeatCard[2];
            if(original!=null)
            {
                selected[0]=available.FirstOrDefault(p=>p.Slot==original.First.Slot &&
                    p.Track.Raw.SequenceEqual(original.First.Track.Raw));
                selected[1]=available.FirstOrDefault(p=>p.Slot==original.Second.Slot &&
                    p.Track.Raw.SequenceEqual(original.Second.Track.Raw));
            }
            var c=Popup("Two-player cards",enough?
                "Choose two different cards. Only valid saved cards with uses left are shown.":
                "You need two different saved cards with uses left. Create them in solo play or import them.",
                630,928);
            UI.Box(c,30,546,868,1,"#444960",null,0);
            UI.Btn(c,"No card",()=>PairDialog(screens,choice,second),30,564,165,47);
            UI.Btn(c,"Cancel",()=>PairDialog(screens,choice,second,original),539,564,136,47);
            var accept=UI.ActionButton(c,"Use cards",()=>Guard(()=>{
                var next=new SeatCards(selected[0],selected[1]);
                store.CheckSeats(next);
                PairDialog(screens,choice,second,next);
            }),687,564,211,47,"\uE73E");
            UI.Label(c,"This choice lasts for one session. Wait for both cards to eject before closing the game.",
                30,503,868,15,UI.Text);
            if(!enough)
            {
                accept.IsEnabled=false;
                UI.Box(c,30,134,868,314,UI.Panel2,UI.Line);
                UI.Label(c,"Prepare two cards",64,173,781,22,UI.Gold,UI.Bold);
                UI.Label(c,"1.  Open Player Cards and create a slot for each player.\n"+
                           "2.  Play solo once with each slot. Wait for the card to eject after Game Over.\n"+
                           "3.  Open Two Players and select a card for each player.",
                           64,227,799,17,UI.White,UI.Font,32);
                UI.Label(c,"Two copies of the same card count as one card.",64,372,768,16,UI.Text);
                return;
            }
            var changes=new List<Action>();
            var scrolls=new ScrollViewer[2];
            Action update=()=>{foreach(var change in changes)change();};
            Action reveal=()=>{
                for(int s=0;s<2;s++)
                    scrolls[s].ScrollToVerticalOffset(Math.Max(0,Array.IndexOf(available,selected[s])-1)*79);
            };
            for(int i=0;i<2;i++)
            {
                int side=i,x=30+i*447;
                string accent=side==0?UI.Gold:UI.Violet;
                UI.Label(c,"Player "+(side+1),x,117,127,19,accent,UI.Bold);
                var title=UI.Label(c,"",x+124,120,286,16,UI.Text,UI.Bold);
                changes.Add(()=>title.Text=selected[side]==null?"Select card":store.Names[selected[side].Slot]);
                var list=new StackPanel();
                scrolls[side]=UI.At(c,new ScrollViewer{Content=list,VerticalScrollBarVisibility=ScrollBarVisibility.Auto,
                    HorizontalScrollBarVisibility=ScrollBarVisibility.Disabled},x,160,421,316);
                foreach(var candidate in available)
                {
                    var item=candidate;
                    string name=store.Names[item.Slot];
                    string details=item.Track.Player+"   ·   "+item.Track.Mode+"   ·   "+item.Track.Uses;
                    var tile=new Canvas{Width=396,Height=71,Margin=new Thickness(0,0,0,8),HorizontalAlignment=HorizontalAlignment.Left};
                    list.Children.Add(tile);
                    var button=UI.Btn(tile,"",()=>{
                        selected[side]=selected[side]==item?null:item;
                        update();
                    },0,0,396,71);
                    AutomationProperties.SetAutomationId(button,"P"+(side+1)+"-"+Storage.Key(item.Slot));
                    var face=UI.At(tile,new Canvas{IsHitTestVisible=false},0,0,396,71);
                    UI.Label(face,item.Slot.ToString("00"),15,21,39,19,accent,UI.Bold);
                    UI.Label(face,name,58,9,301,17,UI.White,UI.Bold);
                    var info=UI.Label(face,details,58,36,322,15,UI.Text);
                    var tick=UI.Label(face,"\uE73E",355,18,31,20,accent,UI.Icon);
                    changes.Add(()=>{
                        bool taken=item.SameAs(selected[1-side]);
                        bool current=selected[side]==item;
                        button.IsEnabled=!taken;
                        button.Background=UI.Color(current?"#453D63":"#252940");
                        button.BorderBrush=UI.Color(current?accent:UI.Line);
                        info.Text=taken?"Same card as Player "+(2-side):details;
                        tick.Visibility=current?Visibility.Visible:Visibility.Hidden;
                        face.Opacity=taken ? 0.54 : 1;
                        AutomationProperties.SetName(button,name+", "+info.Text+(current?", selected":""));
                    });
                }
            }
            var swap=UI.Btn(c,"Swap",()=>{
                var previous=selected[0];selected[0]=selected[1];selected[1]=previous;
                update();reveal();
            },207,564,153,47);
            changes.Add(()=>accept.IsEnabled=swap.IsEnabled=
                selected[0]!=null && selected[1]!=null && !selected[0].SameAs(selected[1]));
            update();reveal();
        }
        public void PairDialog(LocalPair.Screen[] screens,int choice,int second,SeatCards cards=null)
        {
            string input=Storage.PairInputs[choice];
            var c=Popup("Two Players  ·  Beta",choice==0?
                "Keep Player 1 in focus. Your single-display layout is saved for next time.":
                "Experimental controls. Gyro aim is off. Your single-display layout is saved.",630,928);
            UI.Btn(c,"LAN Play",LanDialog,454,18,184,43,UI.Panel2,UI.Violet,UI.Line,15,"\uE968");
            UI.Btn(c,cards==null?"Player cards  ·  Off":"Player cards  ·  "+cards.First.Slot.ToString("00")+"  /  "+cards.Second.Slot.ToString("00"),
                ()=>Guard(()=>ChoosePairCards(screens,choice,second,cards)),650,18,248,43,UI.Panel2,
                cards==null?UI.Text:UI.Gold,UI.Line,15,"\uE8C7");
            UI.Label(c,"Controls",30,113,318,19,UI.White,UI.Bold);
            var pads=new[]{"Mouse and keyboard","Mouse and XInput 1","XInput 1 and XInput 2","Two light guns  ·  Raw Input","Two mice  ·  Raw Input","Two Sindens  ·  Separate borders"};
            for(int i=0;i<pads.Length;i++)
            {
                int id=i;
                bool selected=i==choice;
                UI.Btn(c,pads[i],()=>PairDialog(screens,id,second,cards),30,141+i*41,325,36,
                    selected?"#453D63":"#252940",selected?UI.Gold:UI.Text,selected?"#B59B66":"#3E455F",15,
                    selected?"\uE73E":null);
            }
            UI.Label(c,"Display layout",30,393,322,19,UI.White,UI.Bold);
            if(screens.Length==1)
            {
                UI.Label(c,"Both players share this display.",30,428,325,15,UI.Text);
            }
            else
            {
                for(int i=0;i<2;i++)
                {
                    int target=i;
                    bool selected=(second==0)==(i==0);
                    UI.Btn(c,i==0?"Side by side":"Two displays",()=>PairDialog(screens,choice,target,cards),
                        30+i*167,431,158,40,selected?"#453D63":"#252940",selected?UI.Gold:UI.Text,
                        selected?"#B59B66":"#3E455F",15);
                }
                if(second!=0)
                {
                    string screen="P2 "+screens[second].RelativeTo(screens[0]);
                    if(screens.Length>2)
                        UI.Btn(c,screen,()=>PairDialog(screens,choice,1+second%(screens.Length-1),cards),30,483,325,40,
                              UI.Panel2,UI.Text,UI.Line,15,"\uE72C").ToolTip="Change Player 2 display";
                    else UI.Label(c,screen,30,490,325,15,UI.Text,UI.Bold);
                }
            }
            UI.Box(c,384,116,1,418,"#444960",null,0);
            if(second==0)
            {
                var modes=new[]{"","fit","fill"};
                var labels=new[]{"Windowed","Fit","Fill"};
                var hints=new[]{"Two separate windows.","Fullscreen with original proportions.","Fullscreen stretched to fill each half."};
                int y=screens.Length==1?457:477;
                for(int i=0;i<modes.Length;i++){
                    string mode=modes[i];
                    bool selected=mode==pairSplit;
                    UI.Btn(c,labels[i],()=>Guard(()=>{
                        store.SaveSplitMode(mode);pairSplit=mode;
                        PairDialog(screens,choice,second,cards);
                    }),30+i*110,y,105,34,selected?"#453D63":"#252940",selected?UI.Gold:UI.Text,
                        selected?"#B59B66":"#3E455F",14).ToolTip=hints[i];
                }
                UI.Label(c,hints[Array.IndexOf(modes,pairSplit)],30,y+39,328,14,UI.Muted);
            }
            var right=UI.At(c,new Canvas(),387,-8,518,550);
            var names=new[]{"Aim","Shoot","Pedal","Coin","Start"};
            var first=new[]{"Mouse","Left mouse button","Right mouse button","5","Enter"};
            var other=new[]{"Arrow keys","Right Ctrl","Right Shift / Space","6","8"};
            var pad=new[]{"Stick / D-pad","RT / A","LT / B","View","Start"};
            if(input=="m1" || input=="12")other=pad.ToArray();
            if(input=="12")first=pad;
            if(input=="dd"||input=="rr"||input=="ss")
            {
                string kind=input=="dd"?"Mouse":"Light gun";
                first=new[]{kind+" 1","Button 1","Button 2","5","Enter"};
                other=new[]{kind+" 2","Button 1","Button 2","6","8"};
            }
            string pedal1=store.PairPedal(1),pedal2=store.PairPedal(2);
            if(pedal1!="Default")first[2]=pedal1+" / "+(input=="12"?"LT / B":"Button 2");
            if(pedal2!="Default")other[2]=pedal2+(input==""?"":input=="12" || input=="m1"?" / LT / B":" / Button 2");
            UI.Label(right,"Player 1",114,127,158,17,UI.Gold,UI.Bold);
            UI.Label(right,"Player 2",299,127,211,17,UI.Violet,UI.Bold);
            UI.Box(right,30,159,480,1,"#444960",null,0);
            for(int i=0;i<names.Length;i++)
            {
                int y=169+i*30;
                UI.Label(right,names[i],30,y,80,15,UI.Muted);
                UI.Label(right,first[i],114,y,181,15,UI.White,UI.Bold);
                UI.Label(right,other[i],299,y,213,15,UI.White,UI.Bold);
            }
            UI.Box(right,30,324,480,1,"#444960",null,0);
            UI.Label(right,"Start in this order",30,338,283,17,UI.White,UI.Bold);
            bool gunPair=input=="rr"||input=="ss";
            string pairFile=Path.Combine(store.Root,input=="ss"?"cobra-sinden-pair.bin":"cobra-raw-pair.bin");
            if(gunPair && File.Exists(pairFile))
                UI.Btn(right,"Forget pairing",()=>Guard(()=>{
                    if(new FileInfo(pairFile).Length!=16)throw new IOException("Unknown profile. The file was left intact.");
                    File.Delete(pairFile);
                    PairDialog(screens,choice,second,cards);
                }),320,330,190,34,UI.Panel2,UI.Gold,UI.Line,14);
            if(cards!=null)
            {
                UI.Label(right,"After inserting coins, select End on the Card Data Confirm screen.",30,369,482,15,UI.Gold,UI.Bold);
                UI.Label(right,"1.  Player 1 presses "+first[3]+" twice, then selects End and Link Play.\n"+
                           "2.  Player 2 presses "+other[3]+" twice, then selects End and Link Play.\n"+
                           "3.  Choose the same story in both windows.",
                           30,395,482,15,UI.Text,UI.Font,22);
            }
            else UI.Label(right,"1.  Player 1 presses "+first[3]+" twice, then selects Link Play on the right.\n"+
                           "2.  Player 2 presses "+other[3]+" twice, then selects Link Play.\n"+
                           "3.  Select Normal on the left in both windows.",
                           30,369,482,15,UI.Text,UI.Font,22);
            bool available=preview || (File.Exists(store.PairLibrary)&&File.Exists(store.Game));
            string hint=available && cards!=null?"Esc pauses both games. Wait for both cards to eject before closing either window. Closing one ends both games.":available?"Esc pauses or resumes both games. F12 takes a screenshot. Closing one window ends both games.":
                    "Place CobraWorld.exe and cbrpair.dll in the same folder as the launcher.";
            if(gunPair && available)hint=(input=="ss"?"Aim inside each white border. ":"Calibrate to the desktop. ")+
                (File.Exists(pairFile)?"Paired. Click once on each device.":"Click with P1 first, then P2. The pairing is saved on this PC.");
            UI.Label(right,hint,30,477,479,15,available?UI.Text:UI.Red,UI.Font,22);
            UI.Box(c,30,546,868,1,"#444960",null,0);
            var res=UI.Btn(c,pairHd?"Video   ·   1080p":"Video   ·   720p",
                ()=>{pairHd=!pairHd;PairDialog(screens,choice,second,cards);},30,564,177,47,
                UI.Panel2,pairHd?UI.Gold:UI.Text,UI.Line,15,"\uE7F4");
            res.ToolTip="Change the resolution for both windows. Choose 720p if the game stutters.";
            var audio=UI.Btn(c,pairSound?"Audio   ·   Both":"Audio   ·   Player 1",
                ()=>{pairSound=!pairSound;PairDialog(screens,choice,second,cards);},219,564,221,47,
                UI.Panel2,pairSound?UI.Gold:UI.Text,UI.Line,15,"\uE767");
            audio.ToolTip="Playing both windows through the same speakers may cause an echo.";
            UI.Btn(c,"Cancel",HidePopup,539,564,136,47);
            UI.ActionButton(c,"Start both",()=>LaunchPair(input,second==0?null:screens[second],cards),687,564,211,47,"\uE768")
                .IsEnabled=available;
        }
        void CancelPair()
        {
#if !RENDER_ONLY
            if(waitingForExit)return;
            if(lan!=null){CancelLan();return;}
            if(pair==null)return;
            pair.Stop(null);
            Popup("Closing both games","Wait for both game windows to close.",164);
#endif
        }
        void LaunchPair(string input,LocalPair.Screen secondary,SeatCards cards)
        {
#if !RENDER_ONLY
            if(PairOpen)return;
            Guard(()=>{
                store.ValidatePair();
                var commands=store.PairCommands(input,cards,pairHd,pairSound,secondary==null?pairSplit:"");
                var c=Popup("Starting two-player mode",secondary==null?
                    "Wait for both windows. Player 1 appears on the left and Player 2 on the right.":
                    "Player 1 appears here and Player 2 on the other display.");
                UI.Btn(c,"Cancel",CancelPair,350,164,159,47);
                var startedUtc=DateTime.UtcNow;
                pair=new LocalPair(host,secondary,WaitingForExit,message=>{
                    pair=null;waitingForExit=false;
                    if(!host.IsVisible)host.Show();
                    Guard(()=>{
                        message=message??LanRelay.CabinetIssue(store.Root,1,startedUtc)
                                       ??LanRelay.CabinetIssue(store.Root,2,startedUtc);
                        store.Reload();
                        ShowPage(0);
                        if(message!=null)Notice("Two-player session ended",message);
                    });
                });
                pair.Start(commands);
            });
#endif
        }
        void Launch(bool practice)
        {
#if !RENDER_ONLY
            if(PairOpen)return;
            Guard(()=>{
                var command=store.Command(practice);
                if(!File.Exists(command.FileName))throw new IOException("CobraWorld.exe is missing from the game folder.");
                var process=new Process{StartInfo=command,EnableRaisingEvents=true};
                process.Exited+=delegate{
                    Dispatcher.BeginInvoke(new Action(()=>{
                        int status=process.ExitCode; process.Dispose();
                        host.Show();host.Activate();
                        Guard(()=>{
                            store.Reload(); ShowPage(0);
                            if(status==4) Notice("Game already running","Close the current session before starting another game.");
                            else if(status!=0) Notice("The game closed unexpectedly","Check play-errors.log in the game folder. Error code "+status+".");
                        });
                    }));
                };
                if(!process.Start()){process.Dispose(); throw new IOException("Could not start CobraWorld.exe.");}
                host.Hide();
            });
#endif
        }
    }

    static class Program
    {
        [DllImport("dwmapi.dll")]
        static extern int DwmSetWindowAttribute(IntPtr hwnd,int attribute,ref int value,int bytes);

        static Window LauncherWindow(){
            var area=SystemParameters.WorkArea;
            double fit=Math.Min(1,Math.Min((area.Width-48)/1080,(area.Height-84)/694));
            var win=new Window{
                Title="Cobra The Arcade  ·  CBR2 World",
                WindowStyle=WindowStyle.SingleBorderWindow,WindowStartupLocation=WindowStartupLocation.CenterScreen,
                ResizeMode=ResizeMode.CanMinimize,Background=UI.Color(UI.Ink),
                SizeToContent=SizeToContent.WidthAndHeight,
                Content=new Viewbox{Stretch=Stretch.Uniform,Width=Math.Floor(1080*fit),Height=Math.Floor(694*fit)}
            };
            win.SourceInitialized+=(s,e)=>{
                int dark=1;
                DwmSetWindowAttribute(new WindowInteropHelper(win).Handle,20,ref dark,4);
            };
            return win;
        }

#if RENDER_ONLY
        static void Render(Menu menu,string folder,string name)
        {
            var size=new Size(UI.Width,UI.Height);
            menu.Measure(size);menu.Arrange(new Rect(size));menu.UpdateLayout();
            var output=new RenderTargetBitmap(UI.Width,UI.Height,96,96,PixelFormats.Pbgra32);
            output.Render(menu);
            var encoder=new PngBitmapEncoder();
            encoder.Frames.Add(BitmapFrame.Create(output));
            using(var f=File.Create(Path.Combine(folder,"preview-"+name+".png")))encoder.Save(f);
        }
        static void Test(bool ok)
        {
            if(!ok)throw new InvalidOperationException("Launcher test failed.");
        }
        static void SealPreview(string root,byte[] sample)
        {
            using(var reader=new BinaryReader(File.OpenRead(Path.Combine(root,"..","CBR2.elf"))))
            {
                int crc=0;
                for(int i=0;i<67;i++)
                {
                    reader.BaseStream.Position=0x48CC90+2*((crc>>8)^sample[i]);
                    crc=((crc<<8)&65535)^reader.ReadUInt16();
                }
                sample[67]=(byte)(crc&255);sample[68]=(byte)(crc>>8);
            }
        }
        static bool PairRefused(Storage files,SeatCards cards)
        {
            try{files.PairCommands("",cards);return false;}
            catch(IOException){return true;}
        }
        static IEnumerable<T> Descendants<T>(DependencyObject node) where T:DependencyObject
        {
            for(int i=0;i<VisualTreeHelper.GetChildrenCount(node);i++)
            {
                var child=VisualTreeHelper.GetChild(node,i);
                if(child is T)yield return (T)child;
                foreach(var item in Descendants<T>(child))yield return item;
            }
        }
        static Button PairButton(Menu menu,string name)
        {
            var size=new Size(UI.Width,UI.Height);
            menu.Measure(size);menu.Arrange(new Rect(size));menu.UpdateLayout();
            var popup=menu.Children[menu.Children.Count-1];
            return Descendants<Button>(popup).Single(b=>AutomationProperties.GetName(b)==name ||
                AutomationProperties.GetAutomationId(b)==name);
        }
        static void PairClick(Menu menu,string name)
        {
            var button=PairButton(menu,name);
            Test(button.IsEnabled);
            // Only dispatch the WPF event on a disconnected canvas. No Mouse, Window or keyboard.
            button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
            menu.UpdateLayout();
        }
        static bool CardHint(Menu menu)
        {
            return Descendants<TextBlock>(menu).Any(t=>t.Text.Contains("Card Data Confirm"));
        }
        static void PreviewPairCards(Storage files,string root,string temp,string fixture,byte[] sample,
            LocalPair.Screen[] panels,int empty,int damaged,int first,int duplicate)
        {
            var one=files.Seat(first);
            var copy=files.Seat(duplicate);
            Test(one!=null && copy!=null && one.SameAs(copy));
            Test(files.Seat(empty)==null && files.Seat(damaged)==null && files.Seat(0)==null);
            Test(PairRefused(files,new SeatCards(one,one)) && PairRefused(files,new SeatCards(one,copy)) &&
                PairRefused(files,new SeatCards(null,copy)) && PairRefused(files,new SeatCards(one,null)));
            var menu=new Menu(null,files,true);
            menu.ChoosePairCards(panels,0,0,null);
            Render(menu,root,"pair-cards-needed");
            Test(!PairButton(menu,"Use cards").IsEnabled && !CardHint(menu));
            var other=(byte[])sample.Clone();
            other[0]=0x47;other[1]=0x22;other[2]=0x25;other[3]=0x3A;other[61]=59;
            SealPreview(root,other);
            File.WriteAllBytes(fixture,other);
            int second=files.Add("Second player",fixture);
            files.Select(first);
            var two=files.Seat(second);
            Test(two!=null && two.Track.Player=="Lady" && !one.SameAs(two));
            var cards=new SeatCards(one,two);
            foreach(string mode in Storage.PairInputs)
            {
                var pair=files.PairCommands(mode,cards);
                Test(pair.Length==2);
                for(int i=0;i<2;i++)
                {
                    var env=pair[i].EnvironmentVariables;
                    Test(env["CBR_PAIR_TOKEN"]==pair[0].EnvironmentVariables["CBR_PAIR_TOKEN"] &&
                         env["CBR_PAIR_SIDE"]==(i+1).ToString() && env["CBR_PAIR_CARDS"]=="1" &&
                         env["CBR_CARD_FILE"]=="cards/"+Storage.Key(i==0?first:second)+".cbr" &&
                         !env.ContainsKey("CBR_GYRO") && !env.ContainsKey("CBR_GYRO_SENSITIVITY") &&
                         (mode=="" ? !env.ContainsKey("CBR_PAIR_INPUT") : env["CBR_PAIR_INPUT"]==mode));
                }
                foreach(var plain in files.PairCommands(mode))
                    Test(!plain.EnvironmentVariables.ContainsKey("CBR_PAIR_CARDS") &&
                         !plain.EnvironmentVariables.ContainsKey("CBR_CARD_FILE"));
            }
            menu.PairDialog(panels,0,0);
            Render(menu,root,"pair-cards-off");
            Test(!CardHint(menu));
            PairClick(menu,"Player cards  ·  Off");
            Test(!PairButton(menu,"Use cards").IsEnabled);
            PairClick(menu,"P1-"+Storage.Key(first));
            Test(!PairButton(menu,"P2-"+Storage.Key(first)).IsEnabled &&
                 !PairButton(menu,"P2-"+Storage.Key(duplicate)).IsEnabled &&
                 !PairButton(menu,"Use cards").IsEnabled);
            PairClick(menu,"P2-"+Storage.Key(second));
            Test(!PairButton(menu,"P1-"+Storage.Key(second)).IsEnabled);
            Render(menu,root,"pair-cards-pick");
            PairClick(menu,"Swap");
            Test(!PairButton(menu,"P2-"+Storage.Key(second)).IsEnabled);
            PairClick(menu,"Use cards");
            Test(CardHint(menu));
            PairClick(menu,"XInput 1 and XInput 2");
            PairClick(menu,"Two displays");
            Test(CardHint(menu));
            Render(menu,root,"pair-cards");
            PairClick(menu,"Player cards  ·  "+second.ToString("00")+"  /  "+first.ToString("00"));
            PairClick(menu,"No card");
            Test(!CardHint(menu));
            Test(files.Selected==first && new Storage(temp).Selected==first &&
                 File.ReadAllBytes(files.FileFor(first)).SequenceEqual(sample) &&
                 File.ReadAllBytes(files.FileFor(second)).SequenceEqual(other));
            var solo=files.Command().EnvironmentVariables;
            Test(!solo.ContainsKey("CBR_PAIR_CARDS") && solo["CBR_CARD_FILE"]=="cards/"+Storage.Key(first)+".cbr");
            string path=files.FileFor(second);
            foreach(byte uses in new byte[]{1,64,0,0x80,65})
            {
                other[61]=uses;
                SealPreview(root,other);
                File.WriteAllBytes(path,other);
                Test(files.Inspect(second)!=null && (files.Seat(second)!=null)==(uses==1 || uses==64));
                Test(PairRefused(files,cards)); // Even a valid external update invalidates an old choice.
            }
            other[61]=59;SealPreview(root,other);other[67]^=1;
            File.WriteAllBytes(path,other);
            Test(files.Seat(second)==null && PairRefused(files,cards));
            File.WriteAllBytes(path,other.Take(68).ToArray());
            Test(files.Seat(second)==null && PairRefused(files,cards));
        }
        static int Preview()
        {
            string root=AppDomain.CurrentDomain.BaseDirectory;
            if(new DirectoryInfo(root).Name!="launcher-assets")return 2;
            string temp=Directory.CreateDirectory(Path.Combine(root,"fixture-"+Guid.NewGuid().ToString("N"))).FullName;
            try
            {
                var files=new Storage(temp);
                Test(files.PairCommands().All(cmd=>!cmd.EnvironmentVariables.ContainsKey("CBR_PAIR_PEDAL")));
                files.ArcadeSave(new Dictionary<string,string>{{"pedal1","A"},{"pedal2","RightShift"}});
                var savedPedals=new Storage(temp);
                foreach(string mode in Storage.PairInputs){
                    var pair=savedPedals.PairCommands(mode);
                    Test(pair[0].EnvironmentVariables["CBR_PAIR_PEDAL"]=="65" &&
                         pair[1].EnvironmentVariables["CBR_PAIR_PEDAL"]=="161");
                }
                Test(!files.Command().EnvironmentVariables.ContainsKey("CBR_PAIR_PEDAL") &&
                     !files.LanCommand(true,new string('a',32),null).EnvironmentVariables.ContainsKey("CBR_PAIR_PEDAL"));
                files.ArcadeSave(new Dictionary<string,string>{{"pedal1","Space"},{"pedal2","Default"}});
                bool conflict=false;
                try{files.PairCommands();}catch(IOException){conflict=true;}
                Test(conflict);
                files.ArcadeSave(new Dictionary<string,string>{{"pedal1","Default"},{"pedal2","Default"}});
                File.WriteAllText(files.Settings,"resolution=720p\r\n; unrecognized\r\nother=keep\r\n");
                var v=files.Values(0);Test(v.Length==21 && v[20]=="0" && v[10]=="60" && v[11]=="0" && v[8]=="0" && v[9]=="0");v[5]="75";files.Save(1,v);files.Save(0,files.Values(1));
                Test(File.ReadAllText(files.Settings).Contains("other=keep")&&files.Values(0)[5]=="75");
                Test(!files.Command().EnvironmentVariables.ContainsKey("CBR_CARD_FILE"));
                v[6]="2";files.Save(0,v);Test(new Storage(temp).Values(0)[6]=="2");v[6]="0";files.Save(0,v);
                var menu=new Menu(null,files,true);
                Test(files.CabinetKeys().SequenceEqual(new[]{2,3,4}));
                menu.ShowPage(2);Render(menu,root,"service-tab");
                menu.Cabinet();Render(menu,root,"service");
                PairClick(menu,"Test menu F8");
                PairClick(menu,"Service F9");
                PairClick(menu,"Enter / Confirm F10");
                PairClick(menu,"Save keys");
                Test(new Storage(temp).CabinetKeys().SequenceEqual(new[]{8,9,10}));
                menu.Cabinet();PairClick(menu,"Defaults");PairClick(menu,"Cancel");
                Test(files.CabinetKeys().SequenceEqual(new[]{8,9,10}));
                menu.Cabinet();PairClick(menu,"Test menu F9");PairClick(menu,"Save keys");
                Test(files.CabinetKeys().SequenceEqual(new[]{9,8,10}));
                menu.Cabinet();PairClick(menu,"Defaults");PairClick(menu,"Save keys");
                Test(files.CabinetKeys().SequenceEqual(new[]{2,3,4}));
                menu.ShowPage(0);
                Render(menu,root,"home");
                menu.Practice();Render(menu,root,"practice");PairClick(menu,"Cancel");
                Test(files.Command(true).EnvironmentVariables["CBR_PRACTICE"]=="1");
                var setup=files.PairCommands("",null,true,true);
                Test(setup.All(a=>a.EnvironmentVariables["CBR_PAIR_HD"]=="1") &&
                     !setup[0].EnvironmentVariables.ContainsKey("CBR_PAIR_SOUND") &&
                     setup[1].EnvironmentVariables["CBR_PAIR_SOUND"]=="1" &&
                     setup.All(a=>!a.EnvironmentVariables.ContainsKey("CBR_PRACTICE")));
                menu.ShowPage(1);menu.NamePrompt(null,false);Render(menu,root,"create");
                menu.ShowPage(0);
                menu.PairInstructions();Render(menu,root,"pair");
                PairClick(menu,"Fill");Test(files.SplitMode=="fill");
                menu.PairInstructions();Render(menu,root,"pair-fill");
                Test(files.PairCommands("",null,false,false,files.SplitMode).All(cmd=>cmd.EnvironmentVariables["CBR_PAIR_SPLIT"]=="fill"));
                Test(!files.Command().EnvironmentVariables.ContainsKey("CBR_PAIR_SPLIT"));
                PairClick(menu,"Fit");Test(files.SplitMode=="fit");
                PairClick(menu,"Windowed");Test(files.SplitMode=="");
                var halves=LocalPair.Split(new Int32Rect(-3841,20,3841,2160));
                Test(halves[0].Width==1920 && halves[1].Width==1921 && halves[1].X==-1921 && halves[1].Height==2160);
                PairClick(menu,"LAN Play");Render(menu,root,"lan-host");
                PairClick(menu,"Change");
                PairClick(menu,"Join   ·   P2");Render(menu,root,"lan-join");
                menu.LanProgress(true,"192.168.10.100","ABCDE-FGHJK-LMNPQ-RSTUV",true);
                Render(menu,root,"lan-room");
                foreach(bool h in new[]{true,false}){
                    var cmd=files.LanCommand(h,Guid.NewGuid().ToString("N"),null);
                    Test(cmd.EnvironmentVariables["CBR_PAIR_SIDE"]==(h?"1":"2") &&
                        cmd.EnvironmentVariables["CBR_PAIR_LAN"]=="1" && !cmd.EnvironmentVariables.ContainsKey("CBR_CARD_FILE"));
                }
                menu.PairInstructions();
                PairClick(menu,"Video   ·   720p");PairClick(menu,"Audio   ·   Player 1");
                Test(PairButton(menu,"Video   ·   1080p").IsEnabled && PairButton(menu,"Audio   ·   Both").IsEnabled);
                Render(menu,root,"pair-hd");
                menu.PairInstructions();
                var panels=new[]{new LocalPair.Screen(new IntPtr(1),new Int32Rect(0,0,2560,1390)),
                    new LocalPair.Screen(new IntPtr(2),new Int32Rect(-1920,-240,1920,1040)),
                    new LocalPair.Screen(new IntPtr(3),new Int32Rect(110,-2160,3840,2112))};
                menu.PairDialog(panels,2,1);Render(menu,root,"pair-displays");
                foreach(string mode in Storage.PairInputs)
                {
                    var commands=files.PairCommands(mode);
                    foreach(var psi in commands)
                        Test(mode=="" ? !psi.EnvironmentVariables.ContainsKey("CBR_PAIR_INPUT") :
                            psi.EnvironmentVariables["CBR_PAIR_INPUT"]==mode);
                }
                bool refusedPair=false;
                try{files.ValidatePair();}catch(IOException){refusedPair=true;}
                Test(refusedPair);
                foreach(var work in new[]{new Int32Rect(0,0,2560,1390),new Int32Rect(-1920,48,1920,1032),
                                           new Int32Rect(10,55,1280,655),new Int32Rect(1200,-850,900,520)})
                {
                    var box=LocalPair.Placement(work,16,39);
                    foreach(int edge in new[]{0,8,16,32})
                    {
                        var single=LocalPair.Fit(work,edge,2*edge+7);
                        Test(single.X>=work.X && single.Y>=work.Y && single.X+single.Width<=work.X+work.Width &&
                             single.Y+single.Height<=work.Y+work.Height &&
                             Math.Abs(2*single.X+single.Width-2*work.X-work.Width)<=1 &&
                             Math.Abs(2*single.Y+single.Height-2*work.Y-work.Height)<=1 &&
                             Math.Abs((single.Height-2*edge-7)-(single.Width-edge)*9.0/16)<1);
                    }
                    Test(box[0].Width==box[1].Width && box[0].Height==box[1].Height &&
                         box[0].X>=work.X && box[0].X+box[0].Width<box[1].X &&
                         box[1].X+box[1].Width<=work.X+work.Width && box[0].Y==box[1].Y &&
                         box[0].Y>=work.Y && box[0].Y+box[0].Height<=work.Y+work.Height);
                }
                int id=files.Add("Player",null);
                Test(id==1&&!File.Exists(files.FileFor(id)));
                Test(files.Command().EnvironmentVariables["CBR_CARD_FILE"]=="cards/slot01.cbr");
                Test(files.Command().Arguments==""&&files.Command().WorkingDirectory==temp&&!files.Command().UseShellExecute);
                files.Rename(id,"Player · Arcade");
                Test(new Storage(temp).Names[1]=="Player · Arcade");
                menu.ShowPage(0);Render(menu,root,"home-new");
                menu.ShowPage(1);Render(menu,root,"new");
                string fixture=Path.Combine(temp,"demo.cbr");
                // Synthetic data exists only in this offline renderer. No player executable is launched.
                byte[] sample=new byte[69];
                sample[0]=0x3D;sample[1]=0x49;sample[2]=0x42;sample[61]=63;
                sample[51]=0x1F;sample[17]=0x6E;sample[18]=0x28;sample[20]=0x6B;sample[21]=0x1B;
                sample[32]=0x41;sample[33]=0x19;sample[34]=0x80;sample[35]=0x85;sample[36]=0x26;
                sample[12]=0xC0;
                sample[23]=0x4F;sample[24]=0x57;sample[55]=0x22;sample[56]=0x04;sample[57]=0x0B;sample[58]=0xC7;
                SealPreview(root,sample);
                File.WriteAllBytes(fixture,sample);
                int imported=files.Add("Casino Tower",fixture);
                string snapshot=files.Backup(imported);
                Test(files.State(imported)==Storage.CardState.Saved && File.ReadAllBytes(snapshot).SequenceEqual(sample));
                var inspected=files.Inspect(imported);
                Test(inspected.Score(0,0)==103500 && inspected.Score(1,0)==64650 &&
                    inspected.Score(0,4)==0 && inspected.Clear(1,1) && !inspected.Clear(1,2));
                Test(Track.Decode(Path.Combine(root,"..","CBR2.elf"),sample).Player=="BNG");
                Test(files.Command().EnvironmentVariables["CBR_CARD_FILE"]=="cards/slot02.cbr");
                Test(new Storage(temp).Selected==imported);
                var lanSeat=files.Seat(imported);
                Test(lanSeat!=null && files.LanCommand(false,Guid.NewGuid().ToString("N"),lanSeat)
                    .EnvironmentVariables["CBR_CARD_FILE"]=="cards/slot02.cbr");
                Test(files.Command(true).EnvironmentVariables["CBR_PRACTICE"]=="1" &&
                     !files.Command(true).EnvironmentVariables.ContainsKey("CBR_CARD_FILE") &&
                     new Storage(temp).Selected==imported);
                menu.ShowPage(0);Render(menu,root,"home-card");
                menu.ShowPage(1);Render(menu,root,"wallet");
                menu.Filter(1);Render(menu,root,"lady");
                menu.Filter(0);Render(menu,root,"cobra");
                menu.Filter(-1);
                string automatic=files.FileFor(imported)+".bak";
                File.WriteAllBytes(automatic,sample);
                Test(files.Copies(imported).Length==2);
                var historic=Path.Combine(Path.GetDirectoryName(snapshot),"slot02-auto-00134121234567890000.cbr");
                File.WriteAllBytes(historic,sample);
                Test(files.Copies(imported).Contains(historic) && files.InspectFile(historic)!=null);
                menu.Copies();Render(menu,root,"copies");
                Test(Descendants<TextBlock>(menu).Any(t=>t.Text=="Automatic"));
                File.Delete(historic);
                menu.NamePrompt(snapshot,false,true);Render(menu,root,"restore");
                menu.ShowPage(1);
                menu.Levels(files.Inspect(imported));Render(menu,root,"levels");
                menu.ShowPage(2);Render(menu,root,"options");
                menu.PlayerOptions();Render(menu,root,"players");
                PairClick(menu,"P2Eye");PairClick(menu,"P1Style");PairClick(menu,"Meter");
                Descendants<Slider>(menu).Single(x=>AutomationProperties.GetName(x)=="P2 Size").Value=147;
                PairClick(menu,"Save settings");
                var checkPlayers=new Storage(temp).Values(0);
                Test(checkPlayers[9]=="0" && checkPlayers[18]=="1" && checkPlayers[12]=="blue-circle"
                    && checkPlayers[13]=="red-square" && checkPlayers[15]=="147" && checkPlayers[19]=="1");
                files.Save(0,v);menu.ShowPage(3);menu.Updates();Render(menu,root,"updates");menu.ShowPage(2);
                foreach(var language in new[]{"Japanese","English"}){
                    var voiceButton=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Voices (English subtitles), "+language);
                    voiceButton.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Save settings").RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    var expected=language=="Japanese"?"1":"0";
                    Test(new Storage(temp).Values(0)[20]==expected);
                    files.Save(1,files.Values(0));Test(new Storage(temp).Values(1)[20]==expected);
                    menu.ShowPage(2);
                }
                foreach(var m in new[]{"1","2","0"}){
                    var label=m=="1"?"Fullscreen":m=="2"?"Window":"Borderless";
                    var button=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Window mode, "+label);
                    button.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    Test(Descendants<Button>(menu).Any(b=>AutomationProperties.GetName(b)=="Window mode, "+label+", selected"));
                    var saveMode=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Save settings");
                    Test(saveMode.IsEnabled);
                    saveMode.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    Test(new Storage(temp).Values(0)[8]==m && File.ReadAllText(files.Settings).Contains("other=keep"));
                    files.Save(1,files.Values(0));Test(new Storage(temp).Values(1)[8]==m);
                    menu.ShowPage(2);
                }
                Test(!files.OutputsEnabled);
                foreach(var choice in new[]{"Hide","Show"})
                {
                    var hide=choice=="Hide"?"1":"0";
                    var item=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="P1 cursor and crosshair, "+choice);
                    item.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    var save=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Save settings");
                    Test(save.IsEnabled);
                    save.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    var again=new Storage(temp);
                    Test(again.Values(0)[9]==hide && File.ReadAllText(again.Settings).Contains("other=keep"));
                    files.Save(1,again.Values(0));
                    Test(new Storage(temp).Values(1)[9]==hide);
                    menu.ShowPage(2);
                    Test(Descendants<Button>(menu).Any(b=>AutomationProperties.GetName(b)=="P1 cursor and crosshair, "+choice+", selected"));
                    if(hide=="1")Render(menu,root,"hidden-sight");
                }
                foreach(var fps in new[]{"90","120","144","0","60"}){
                    var label=fps=="0"?"Unlimited":fps;
                    var item=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Frame rate limit (FPS), "+label);
                    item.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    bool low=fps=="90"||fps=="144";
                    if((files.Values(0)[11]=="1")!=low){
                        var ctl=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Low Latency Mode, "+(low?"On":"Off"));
                        ctl.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    }
                    var save=Descendants<Button>(menu).Single(b=>AutomationProperties.GetName(b)=="Save settings");
                    Test(save.IsEnabled);
                    save.RaiseEvent(new RoutedEventArgs(Button.ClickEvent));
                    var again=new Storage(temp);
                    Test(again.Values(0)[10]==fps && again.Values(0)[11]==(low?"1":"0") && File.ReadAllText(again.Settings).Contains("other=keep"));
                    files.Save(1,again.Values(0));
                    Test(new Storage(temp).Values(1)[10]==fps);
                    menu.ShowPage(2);
                    if(fps=="144")Render(menu,root,"rate");
                }
                var oldProfiles=File.ReadAllBytes(files.Profiles);
                var originalSettings=File.ReadAllBytes(files.Settings);
                menu.Outputs();Render(menu,root,"outputs-off");PairClick(menu,"Cancel");
                Test(File.ReadAllBytes(files.Settings).SequenceEqual(originalSettings));
                menu.Outputs();PairClick(menu,"Turn on");
                Test(files.OutputsEnabled && new Storage(temp).OutputsEnabled && !menu.Edited);
                files.Save(0,files.Values(1));
                Test(new Storage(temp).OutputsEnabled && File.ReadAllText(files.Settings).Contains("other=keep"));
                menu.Outputs();PairClick(menu,"Turn off");
                Test(!new Storage(temp).OutputsEnabled && File.ReadAllLines(files.Settings).Contains("cobra_outputs=0") &&
                     File.ReadAllBytes(files.Profiles).SequenceEqual(oldProfiles));
                Test(!files.GyroEnabled && files.GyroGain==100);
                Test(!files.Command().EnvironmentVariables.ContainsKey("CBR_GYRO") &&
                     !files.Command().EnvironmentVariables.ContainsKey("CBR_GYRO_SENSITIVITY"));
                menu.Gyro();Render(menu,root,"gyro-off");
                var previous=File.ReadAllBytes(files.Settings);
                foreach(int value in new[]{25,300,100})
                {
                    files.SaveGyro(true,value);
                    var opts=new Storage(temp);
                    Test(opts.GyroEnabled && opts.GyroGain==value);
                    var command=opts.Command();
                    Test(command.EnvironmentVariables["CBR_GYRO"]=="1" &&
                         command.EnvironmentVariables["CBR_GYRO_SENSITIVITY"]==value.ToString() &&
                         command.EnvironmentVariables["CBR_CARD_FILE"]=="cards/slot02.cbr");
                    var commands=opts.PairCommands();
                    string token=commands[0].EnvironmentVariables["CBR_PAIR_TOKEN"];
                    Test(Regex.IsMatch(token,"^[0-9a-f]{32}$")&&
                         token!=opts.PairCommands()[0].EnvironmentVariables["CBR_PAIR_TOKEN"]);
                    for(int i=0;i<2;i++)
                    {
                        var env=commands[i].EnvironmentVariables;
                        Test(commands[i].FileName==opts.Game && commands[i].WorkingDirectory==temp &&
                             commands[i].Arguments=="" && !commands[i].UseShellExecute &&
                             env["CBR_PAIR_TOKEN"]==token && env["CBR_PAIR_SIDE"]==(i+1).ToString() &&
                             !env.ContainsKey("CBR_GYRO") && !env.ContainsKey("CBR_GYRO_SENSITIVITY") &&
                             !env.ContainsKey("CBR_CARD_FILE"));
                    }
                    Test(!opts.Command().EnvironmentVariables.ContainsKey("CBR_PAIR_TOKEN"));
                }
                menu.ShowPage(2);menu.Gyro();Render(menu,root,"gyro");
                files.SaveGyro(false,100);
                Test(!new Storage(temp).Command().EnvironmentVariables.ContainsKey("CBR_GYRO"));
                Test(files.Values(1).SequenceEqual(v) && File.ReadAllBytes(files.Settings).SequenceEqual(previous));
                menu.ShowPage(3);Render(menu,root,"help");
                files.Select(0);Test(new Storage(temp).Selected==0);
                File.WriteAllBytes(fixture,new byte[68]);
                bool refused=false;
                try{files.Add("Bad",fixture);}catch(IOException){refused=true;}
                Test(refused&&files.Names.Count==3);
                var damaged=(byte[])sample.Clone();
                damaged[30]^=1;
                File.WriteAllBytes(fixture,damaged);
                refused=false;
                try{files.Add("Invalid CRC",fixture);}catch(IOException){refused=true;}
                Test(refused && files.Names.Count==3 && !File.Exists(files.FileFor(3)));
                int restore=files.Add("Restored · Æ",snapshot);
                var opened=new Storage(temp);
                Test(restore!=imported && opened.Selected==restore && opened.Names[restore]=="Restored · Æ" &&
                    File.ReadAllBytes(files.FileFor(restore)).SequenceEqual(sample));
                int restoredAuto=opened.Add("Automatic",automatic);
                Test(restoredAuto!=restore && restoredAuto!=imported &&
                    File.ReadAllBytes(files.FileFor(restoredAuto)).SequenceEqual(sample));
                Test(File.ReadAllBytes(snapshot).SequenceEqual(sample) && File.ReadAllBytes(automatic).SequenceEqual(sample));
                Test(File.ReadAllBytes(files.FileFor(imported)).SequenceEqual(sample));
                File.WriteAllBytes(files.FileFor(imported),damaged);
                opened.Select(imported);
                Test(opened.Inspect(imported)==null);
                refused=false;
                try{opened.Command();}catch(IOException){refused=true;}
                Test(refused && opened.Copies(imported).Length==2);
                var damagedMenu=new Menu(null,opened,true);
                damagedMenu.ShowPage(1);Render(damagedMenu,root,"damaged");
                opened.Select(restore);
                Test(opened.Inspect(restore).Score(1,0)==64650 && opened.Inspect(restore).Player=="BNG");
                PreviewPairCards(opened,root,temp,fixture,sample,panels,id,imported,restore,restoredAuto);
                return 0;
            }
            finally
            {
                var dir=new DirectoryInfo(temp);
                if(dir.Parent.FullName==new DirectoryInfo(root).FullName.TrimEnd(Path.DirectorySeparatorChar)&&dir.Name.StartsWith("fixture-")
                   &&(dir.Attributes&FileAttributes.ReparsePoint)==0)dir.Delete(true);
            }
        }
#endif
        [STAThread]
        public static int Main()
        {
            System.Threading.Thread.CurrentThread.CurrentUICulture=CultureInfo.GetCultureInfo("en-US");
            System.Threading.Thread.CurrentThread.CurrentCulture=CultureInfo.GetCultureInfo("en-US");
#if RENDER_ONLY
            try{return Preview();} catch(Exception e){Console.Error.WriteLine(e);return 1;}
#else
            int action=LocalUpdates.Start();
            if(action>=0)return action;
            bool fresh;
            using(var instance=new Mutex(true,@"Local\CobraWorldLauncher",out fresh))
            {
                if(!fresh)return 4;
                try
                {
                    var app=new Application{ShutdownMode=ShutdownMode.OnMainWindowClose};
                    var files=new Storage(AppDomain.CurrentDomain.BaseDirectory);
                    if(Environment.GetEnvironmentVariable("SVEA_LAUNCH_MODE")!="menu" && Arcade.AutoRun(files))return 0;
                    var win=LauncherWindow();
                    var view=new Menu(win,files,false);
                    ((Viewbox)win.Content).Child=view;
                    win.Closing+=(s,e)=>{if(view.Edited || view.PairOpen){e.Cancel=true;view.CloseRequest();}};
                    win.PreviewKeyDown+=(s,e)=>{if(e.Key==Key.Escape){e.Handled=true;view.Escape();}};
                    return app.Run(win);
                }
                catch(Exception e)
                {
                    MessageBox.Show(e.Message,"Cobra The Arcade",MessageBoxButton.OK,MessageBoxImage.Warning);
                    return 1;
                }
            }
#endif
        }
    }
}

namespace CbrLauncher
{
    sealed partial class Menu
    {
        public void PlayerOptions(){EditPlayers((string[])draft.Clone());}
        void EditPlayers(string[] data)
        {
            var c=Popup("Player options","P1 also applies to solo play. Each linked cabinet uses its own player's crosshair.",557,850);
            var styles=new[]{"standard","blue-circle","red-square","high-contrast"};
            var labels=new[]{"Standard","Blue circle","Red square","High contrast"};
            for(int i=0;i<2;++i){
                int seat=i,x=30+i*401,visibility=seat==0?9:18;
                string player="P"+(seat+1);
                var color=seat==0?UI.Mint:UI.Gold;
                UI.Box(c,x,109,388,254,UI.Panel,UI.Line,12);
                UI.Label(c,player+" crosshair",x+17,126,185,19,color,UI.Bold);
                bool hidden=data[visibility]=="1";
                var eye=UI.Btn(c,hidden?"Hidden":"Visible",()=>{
                    data[visibility]=hidden?"0":"1";EditPlayers(data);
                },x+238,120,133,36,UI.Panel2,hidden?UI.Muted:color,UI.Line);
                eye.ToolTip="Toggle the cursor and crosshair for "+player;
                AutomationProperties.SetAutomationId(eye,player+"Eye");
                int style=Array.IndexOf(styles,data[12+seat]);
                UI.Label(c,"Style",x+17,176,112,16,UI.Text);
                var cycle=UI.Btn(c,(style<0?"Custom":labels[style])+"    \u203a",()=>{
                    data[12+seat]=styles[(style+1)%styles.Length];EditPlayers(data);
                },x+142,166,229,40);
                cycle.ToolTip="Cycle through crosshair styles";
                AutomationProperties.SetAutomationId(cycle,player+"Style");
                for(int j=0;j<2;j++){
                    int k=14+seat+2*j,y=219+j*67;
                    string property=j==0?"Size":"Thickness";
                    int value=int.Parse(data[k],CultureInfo.InvariantCulture);
                    UI.Label(c,property,x+17,y,177,16,UI.Text);
                    var pct=UI.Label(c,value+" %",x+268,y,102,16,color,UI.Bold);
                    pct.TextAlignment=TextAlignment.Right;
                    var bar=UI.At(c,new Slider{Minimum=50,Maximum=j==0?250:300,Value=value,
                        TickFrequency=1,IsSnapToTickEnabled=true,IsMoveToPointEnabled=true},x+14,y+25,360,26);
                    AutomationProperties.SetName(bar,player+" "+property);
                    bar.ValueChanged+=(s,e)=>{data[k]=((int)e.NewValue).ToString(CultureInfo.InvariantCulture);pct.Text=data[k]+" %";};
                }
            }
            var latency=UI.Btn(c,"Latency meter    "+(data[19]=="1"?"On":"Off"),()=>{
                data[19]=data[19]=="1"?"0":"1";EditPlayers(data);
            },30,387,218,49,UI.Panel2,data[19]=="1"?UI.Gold:UI.White,UI.Line,16);
            AutomationProperties.SetAutomationId(latency,"Meter");
            UI.Label(c,"Shows input to the arcade I/O board (JVS) and to a normal shot in ms. Averages up to 32 samples. Display delay is excluded.",268,386,554,15,UI.Text,UI.Font,21);
            UI.Box(c,30,457,790,1,UI.Line,null,0);
            UI.Label(c,"Saves all changes on the Settings page.",30,492,403,15,UI.Muted);
            UI.Btn(c,"Cancel",HidePopup,448,480,154,49);
            UI.ActionButton(c,"Save settings",()=>Guard(()=>{store.Save(0,data);ShowPage(2);}),615,480,205,49);
        }
        public void Updates()
        {
            string root=store.Root;
            bool available=LocalUpdates.Available(root),on=LocalUpdates.Enabled(root);
            var c=Popup("Local updates",available?
                "At startup, check Test-4K for a newer local release. Verify the program files against the release manifest before installing them.":
                "RC9 is a standalone installation. Install future versions in a new folder. Back up your cards and settings before moving them.",338,665);
            UI.Label(c,"Cards, saves, controls and settings stay in this installation.",30,137,603,16,UI.Mint);
            UI.Label(c,LocalUpdates.Status(root),30,176,604,15,UI.Text,UI.Font,21);
            if(available)UI.Btn(c,"Automatic updates    "+(on?"On":"Off"),()=>Guard(()=>{
                LocalUpdates.Enable(root,!on);Updates();
            }),30,259,271,48,UI.Panel2,on?UI.Gold:UI.White,UI.Line);
            UI.ActionButton(c,"Done",HidePopup,479,259,156,48);
        }
    }
}

namespace CbrLauncher
{
    // Test-4K is a trusted local build directory. Never consume a network URL,
    // a manifest-supplied path, a player file or an unaudited test executable.
    static class LocalUpdates
    {
        const string Launcher="CobraLauncher.exe", Helper="Apply.exe";
        static readonly string[] Programs=("CobraWorld.exe tc4link.dll chdr.dll dxcompiler.dll jpeg62.dll libpng16.dll libsharpyuv.dll libwebp.dll msvcp140.dll msvcp140_atomic_wait.dll vcruntime140.dll vcruntime140_1.dll z.dll zstd.dll "+Launcher).Split(' ');
        static string Src(string r){return Path.Combine(r,"Test-4K");}
        static string Manifest(string r){return Path.Combine(r,@"qa\perf-v6\beta-files.json");}
        static string Folder(string r){return Path.Combine(r,"Updates");}
        static string Meta(string r,string name){return Path.Combine(Folder(r),name);}
        static void Check(string p){
            if((File.GetAttributes(p)&FileAttributes.ReparsePoint)!=0)throw new IOException("Unexpected link.");
        }
        static void Setup(string r){
            Check(r); Directory.CreateDirectory(Folder(r));Check(Folder(r));
        }
        public static bool Available(string r){return Directory.Exists(Src(r)) && File.Exists(Manifest(r));}
        public static bool Enabled(string r){return !File.Exists(Meta(r,"disabled"));}
        public static void Enable(string r,bool yes){
            Setup(r);
            if(yes)File.Delete(Meta(r,"disabled"));else Write(Meta(r,"disabled"),"off");
        }
        static void Write(string path,string value){
            string temp=path+"."+Guid.NewGuid().ToString("N");
            try{
                using(var f=new FileStream(temp,FileMode.CreateNew,FileAccess.Write,FileShare.None)){
                    byte[] b=Encoding.UTF8.GetBytes(value);f.Write(b,0,b.Length);f.Flush(true);
                }
                if(File.Exists(path)){Check(path);File.Replace(temp,path,null);}
                else File.Move(temp,path);
            }finally{File.Delete(temp);}
        }
        static void Report(string r,string message){
            try{Setup(r);Write(Meta(r,"status.txt"),DateTime.Now.ToString("yyyy-MM-dd HH:mm")+"   "+message);}catch{}
        }
        public static string Status(string r){
            var p=Meta(r,"status.txt");
            if(!File.Exists(p))return "No local update has been installed yet.";
            Check(Folder(r));Check(p);return File.ReadAllText(p);
        }
        static string Hash(Stream f){
            using(var h=System.Security.Cryptography.SHA256.Create())
                return BitConverter.ToString(h.ComputeHash(f)).Replace("-","").ToLowerInvariant();
        }
        static string Hash(string path){Check(path);using(var f=File.OpenRead(path))return Hash(f);}
        static string Stamp(string r){
            Check(r);Check(Src(r));Check(Path.Combine(r,"qa"));Check(Path.Combine(r,@"qa\perf-v6"));Check(Manifest(r));
            var m=new FileInfo(Manifest(r));if(m.Length>2097152)throw new InvalidDataException();
            return m.LastWriteTimeUtc.Ticks.ToString(CultureInfo.InvariantCulture)+" "+Hash(m.FullName);
        }
        static bool Newer(string r,string stamp){
            var file=Meta(r,"installed.txt");
            if(!File.Exists(file))return true;
            Check(file);
            var prior=File.ReadAllText(file).Split(' ');var next=stamp.Split(' ');
            return long.Parse(next[0])>long.Parse(prior[0]) && prior[1]!=next[1];
        }
        static void Recover(string r){
            var marker=Meta(r,"pending.txt");
            if(!File.Exists(marker))return;
            Check(marker);
            string[] pending=File.ReadAllLines(marker);
            if(File.Exists(Meta(r,"installed.txt")) && File.ReadAllText(Meta(r,"installed.txt"))==pending[0]){
                File.Delete(marker);return;
            }
            foreach(var n in Programs.Reverse()){
                if(!pending.Skip(1).Contains(n))continue;
                var old=Meta(r,n+".old");
                if(!File.Exists(old))continue;
                Check(old);Check(Path.Combine(r,n));
                File.Replace(old,Path.Combine(r,n),null);
            }
            File.Delete(marker);
            Report(r,"The previous version was restored.");
        }
        static void Apply(string r){
            Setup(r);Recover(r);
            if(!Enabled(r)||!Available(r))return;
            var stamp=Stamp(r);
            if(!Newer(r,stamp))return;
            var json=new System.Web.Script.Serialization.JavaScriptSerializer();
            var info=json.Deserialize<Dictionary<string,Dictionary<string,object[]>>>(File.ReadAllText(Manifest(r)))["program"];
            var files=new List<string>();
            try{
                foreach(var n in Programs){
                    var dest=Path.Combine(r,n);var src=Path.Combine(Src(r),n);
                    string hash=(string)info[n][1];
                    Check(src);Check(dest);
                    if(new FileInfo(src).Length!=Convert.ToInt64(info[n][0]) || Hash(src)!=hash)
                        throw new InvalidDataException("Release mismatch: "+n);
                    if(Hash(dest)==hash)continue;
                    var staged=Meta(r,n+".new");
                    File.Delete(staged);
                    files.Add(n);
                    File.Copy(src,staged);
                    if(Hash(staged)!=hash)throw new InvalidDataException();
                }
                if(Stamp(r)!=stamp)throw new InvalidDataException();
                foreach(var n in files)File.Delete(Meta(r,n+".old"));
                if(files.Count!=0){
                    Write(Meta(r,"pending.txt"),stamp+"\n"+String.Join("\n",files));
                    foreach(var n in files){
                        var dest=Path.Combine(r,n);
                        File.Replace(Meta(r,n+".new"),dest,Meta(r,n+".old"));
                        if(Hash(dest)!=(string)info[n][1])throw new InvalidDataException();
                    }
                }
                Write(Meta(r,"installed.txt"),stamp);
                File.Delete(Meta(r,"pending.txt"));
                Report(r,files.Count==0?"Up to date.":"Update installed. "+files.Count+" program files replaced.");
            }catch{Recover(r);throw;}
            finally{foreach(var n in files)try{File.Delete(Meta(r,n+".new"));}catch{}}
        }
        static void Run(string exe,string args){
            var psi=new ProcessStartInfo(exe,args){UseShellExecute=false,WorkingDirectory=Path.GetDirectoryName(exe)};
            if(args.StartsWith("--apply")){psi.CreateNoWindow=true;psi.WindowStyle=ProcessWindowStyle.Hidden;}
            using(var child=Process.Start(psi)){}
        }
        public static int Start(){
            var args=Environment.GetCommandLineArgs().Skip(1).ToArray();
            string exe=Assembly.GetExecutingAssembly().Location;
            string root=Path.GetDirectoryName(exe);
            bool quiet=args.Contains("--update-only");
            bool helper=Path.GetFileName(exe)==Helper && Path.GetFileName(root)=="Updates";
            if(helper)root=Path.GetDirectoryName(root);
            bool restart=false;int result=0;
            try{
                if(helper){
                    if(args.Length<2||args[0]!="--apply")return 5;
                    int pid=int.Parse(args[1]);
                    try{using(var owner=Process.GetProcessById(pid))if(!owner.WaitForExit(15000))return 6;}
                    catch(ArgumentException){}
                    restart=!quiet;
                }else if(args.Contains("--updated") || (!File.Exists(Meta(root,"pending.txt")) &&
                    (!Available(root)||!Enabled(root))))return quiet?0:-1;
                bool first;
                using(var guard=new Mutex(true,@"Local\CobraWorldLauncher",out first)){
                    if(!first)return 4;
                    if(Process.GetProcessesByName("CobraWorld").Length>0){
                        Report(root,"Update deferred while the game is running.");
                        return quiet?7:helper?0:-1;
                    }
                    if(helper)Apply(root);
                    else{
                        Setup(root);
                        if(!File.Exists(Meta(root,"pending.txt")) && !Newer(root,Stamp(root)))return quiet?0:-1;
                        string target=Meta(root,Helper);
                        File.Delete(target);File.Copy(exe,target);
                        using(var f=File.OpenRead(target)){
                            if(Hash(f)!=Hash(exe))throw new IOException();
                            Run(target,"--apply "+Process.GetCurrentProcess().Id+(quiet?" --update-only":""));
                        }
                        return 0;
                    }
                }
            }catch(Exception e){
                Report(root,"Update skipped. "+e.Message);
                result=8;
                if(!helper)return quiet?result:-1;
                if(File.Exists(Meta(root,"pending.txt")))restart=false;
            }finally{
                if(restart)try{Run(Path.Combine(root,Launcher),"--updated");}catch{}
            }
            return result;
        }
    }
}
