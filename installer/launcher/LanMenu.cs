// Windows launcher extension. Only an explicit Host or Join starts any network I/O.
using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Net;
using System.Net.Sockets;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Windows;
using System.Windows.Automation;
using System.Windows.Controls;
using System.Windows.Media;
using Path = System.IO.Path;

namespace CbrLauncher
{
    sealed partial class Storage
    {
        public ProcessStartInfo LanCommand(bool create,string token,SeatCard selected)
        {
            if(!System.Text.RegularExpressions.Regex.IsMatch(token??"", "^[0-9a-f]{32}$"))
                throw new ArgumentException("Invalid session code.");
            var cmd=CleanCommand();
            var env=cmd.EnvironmentVariables;
            env["CBR_PAIR_TOKEN"]=token;
            env["CBR_PAIR_SIDE"]=create?"1":"2";
            env["CBR_PAIR_LAN"]="1";
            env["CBR_PAIR_SOUND"]="1";
            if(selected!=null) {
                var current=Seat(selected.Slot);
                if(current==null || !selected.Track.Raw.SequenceEqual(current.Track.Raw))
                    throw new IOException("The card has changed or is no longer available.");
                env["CBR_PAIR_CARDS"]="1";
                env["CBR_CARD_FILE"]="cards/"+Key(selected.Slot)+".cbr";
            }
            return cmd;
        }
        public string LanVersion()
        {
            // Compare actual local copies, including the guest transport.
            using(var h=SHA256.Create()){
                var hashes=new StringBuilder("CBR2-L1");
                foreach(string f in new[]{Game,PairLibrary,Path.Combine(Root,"CBR2.elf")})
                    using(var s=File.OpenRead(f))
                        hashes.Append(Convert.ToBase64String(h.ComputeHash(s)));
                return Convert.ToBase64String(h.ComputeHash(Encoding.ASCII.GetBytes(hashes.ToString())));
            }
        }
    }

    sealed partial class Menu
    {
        string[] addresses;
        int lanIndex;
        string remoteAddress="",remoteCode="";
        bool lanUseCard;
        TextBox Entry(Canvas c,string name,string value,int x,int y,int width,int length,bool readOnly=false)
        {
            var control=UI.At(c,new TextBox{FontFamily=new FontFamily("Consolas"),FontSize=18,
                Foreground=UI.Color(readOnly?UI.Gold:UI.White),Background=UI.Color(UI.Ink),
                BorderBrush=UI.Color(readOnly?UI.Line:UI.Violet),CaretBrush=UI.Color(UI.Gold),
                Padding=new Thickness(10,9,7,6),MaxLength=length,IsReadOnly=readOnly,Text=value,
                VerticalContentAlignment=VerticalAlignment.Center,HorizontalScrollBarVisibility=ScrollBarVisibility.Hidden},x,y,width,49);
            control.GotKeyboardFocus+=(s,e)=>control.SelectAll();
            AutomationProperties.SetName(control,name);
            return control;
        }
        public void LanDialog()
        {
            Guard(()=>{
#if RENDER_ONLY
                addresses=new[]{"192.168.10.100","192.168.20.100"};
#else
                addresses=LanWire.Adapters();
#endif
                lanIndex=0;
                lanUseCard=false;
                remoteCode="";
                LanForm(addresses.Length>0);
            });
        }
        public void LanForm(bool create)
        {
            var c=Popup("LAN   ·   Two PCs",
                "Use the same game version on a trusted local network. One player per PC.",562,766);
            for(int i=0;i<2;i++) {
                bool room=i==0,active=create==room;
                UI.Btn(c,room?"Host   ·   P1":"Join   ·   P2",()=>LanForm(room),30+i*358,110,348,47,
                       active?"#453D63":"#252940",active?UI.Gold:UI.Text,active?"#B59B66":"#3E455F",16);
            }
            bool available=addresses.Length>0;
            if(create) {
                UI.Label(c,"This PC’s IPv4 address",31,181,337,16,UI.White,UI.Bold);
                if(available) {
                    var hostIp=Entry(c,"Host address",addresses[lanIndex],30,210,239,15,true);
                    if(addresses.Length>1)UI.Btn(c,"Change",()=>{lanIndex=(lanIndex+1)%addresses.Length;
                        hostIp.Text=addresses[lanIndex];},280,211,79,47);
                } else UI.Label(c,"No local address found.",30,220,338,16,UI.Red);
                UI.Label(c,"Connection code",389,181,346,16,UI.White,UI.Bold);
                UI.Label(c,"The code appears when you open the room.\nIt works for one connection only.",389,209,346,15,UI.Text,UI.Font,23);
            } else {
                UI.Label(c,"Host IPv4 address",31,181,238,16,UI.White,UI.Bold);
                UI.Label(c,"Connection code",294,181,425,16,UI.White,UI.Bold);
                var ip=Entry(c,"Host IPv4 address",remoteAddress,30,210,240,15);
                var code=Entry(c,"Connection code",remoteCode,293,210,443,30);
                ip.TextChanged+=(s,e)=>remoteAddress=ip.Text;
                code.TextChanged+=(s,e)=>remoteCode=code.Text;
            }
            var seat=store.Seat(store.Selected);
            if(seat==null)lanUseCard=false;
            UI.Btn(c,lanUseCard?"Use card   ·   "+Storage.Key(seat.Slot):"No player card",
                   ()=>{lanUseCard=!lanUseCard;LanForm(create);},30,280,240,46,
                   UI.Panel2,lanUseCard?UI.Gold:UI.Text,UI.Line,15,"\uE8C7").IsEnabled=seat!=null;
            UI.Label(c,seat==null?"To play with a card, select a saved card in your wallet first.":
                "Both players must use cards or both play without them. Each player uses a card on their own PC.",
                294,280,441,15,UI.Text,UI.Font,22);
            UI.Box(c,30,350,706,105,"#141629","#383953",10);
            UI.Label(c,"1.   Host, press 5 twice. If using a card, choose End. Then select Link Play.\n"+
                       "2.   Once the host is waiting, Player 2 repeats these steps. Choose the same story.\n"+
                       "3.   Esc pauses both games. Wait for cards to eject before quitting.",
                       45,364,681,15,UI.White,UI.Font,25);
            UI.Label(c,"TCP "+LanWire.Port+"   ·   Local network only",30,493,281,15,UI.Muted,UI.Bold);
            UI.Btn(c,"Back",PairInstructions,341,486,154,48);
            UI.ActionButton(c,create?"Open room":"Join",()=>Guard(()=>{
                string address=LanWire.Address(create?addresses[lanIndex]:remoteAddress).ToString();
                if(!create && IPAddress.IsLoopback(IPAddress.Parse(address)))throw new ArgumentException("Enter the host’s LAN address.");
                string code=create?LanWire.GenerateCode():LanWire.Normalize(remoteCode);
#if !RENDER_ONLY
                StartLan(create,address,code,lanUseCard?seat:null);
#endif
            }),507,486,229,48,"\uE768").IsEnabled=!create || available;
        }
        public void LanProgress(bool create,string address,string code,bool ready)
        {
            var c=Popup(create?"LAN   ·   Waiting for Player 2":"LAN   ·   Connecting",
                    ready?"Share your address and one-time code with Player 2. The room closes after three minutes.":
                        "Checking the connection and game versions. Play starts when both players are ready.",326,747);
            UI.Label(c,"Host IPv4 address",30,122,223,15,UI.White,UI.Bold);
            UI.Label(c,"Connection code",276,122,396,15,UI.White,UI.Bold);
            Entry(c,"IPv4",address,30,152,224,15,true);
            Entry(c,"One-time code",ready?code:"•••••-•••••-•••••-•••••",275,152,442,24,true);
            UI.Label(c,"Each PC uses its solo controls. Gyro aim is off.",31,251,509,15,UI.Text);
            UI.Btn(c,"Cancel",CancelPair,557,241,160,50);
        }
#if !RENDER_ONLY
        // LAN relies only on the game's existing named-memory transport.
        // Perform socket operations off the WPF thread and keep cancellation
        // available during connect, handshake and partner startup.
        LanWire lan;
        volatile bool cancelledLan;
        void StartLan(bool create,string address,string code,SeatCard selected)
        {
            if(PairOpen)return;
            store.ValidatePair();
            var job=new LanWire(create,selected!=null,store.LanVersion());
            cancelledLan=false;
            lan=job;
            LanProgress(create,address,code,false);
            var worker=new Thread(()=>{
                string issue=null;
                try {
                    job.Connect(address,code,()=>{
                        Dispatcher.BeginInvoke(new Action(()=>{
                            if(lan==job && !cancelledLan)LanProgress(true,address,code,true);
                        }));
                    });
                    using(var relay=new LanRelay(job)) {
                        relay.Start();
                        if(cancelledLan)throw new OperationCanceledException();
                        var cmd=store.LanCommand(create,relay.Token,selected);
                        using(var game=new Process{StartInfo=cmd}) {
                            bool started=false;
                            DateTime startedUtc=DateTime.UtcNow;
                            // Serialize the last cancellation check with the Start call.
                            Dispatcher.Invoke(new Action(()=>{
                                if(cancelledLan || lan!=job || relay.Stopped)return;
                                started=game.Start();
                                if(!started)throw new IOException("Could not start the game.");
                                host.Hide();
                            }));
                            if(!started) {
                                if(cancelledLan)throw new OperationCanceledException();
                                throw new IOException(relay.Error??"The other player left before the game started.");
                            }
                            // Even a cancellation right after Start must supervise
                            // this child. Never terminate it or discard a card write.
                            bool exited=LanRelay.WaitGame(game.WaitForExit,()=>cancelledLan || relay.Stopped,()=>{
                                try {game.Refresh();game.CloseMainWindow();}
                                catch(InvalidOperationException) {}
                                catch(System.ComponentModel.Win32Exception) {}
                            });
                            if(!exited) {
                                // Keep ownership of the session and its modal until
                                // the process really exits. Do not block WPF.
                                Dispatcher.BeginInvoke(new Action(()=>{if(lan==job)WaitingForExit();}));
                                game.WaitForExit();
                            }
                            if(game.ExitCode==4)issue="The game is already running.";
                            else if(game.ExitCode!=0)issue="The game exited with error code "+game.ExitCode+".";
                            else {
                                issue=LanRelay.CabinetIssue(store.Root,create?1:2,startedUtc)??relay.Error;
                                if(issue==null && relay.Received==0)
                                    issue="The players could not start together in time. Create a new room.";
                                else if(issue==null && relay.PartnerClosed)
                                    issue="The other player closed the game window.";
                            }
                        }
                    }
                } catch(SocketException) {
                    issue="Could not connect. Check the host address and make sure TCP port "+LanWire.Port+" is available on your local network.";
                } catch(Exception e) {issue=e.GetBaseException().Message;}
                finally {
                    job.Dispose();
                    Dispatcher.BeginInvoke(new Action(()=>{
                        if(lan!=job)return;
                        lan=null;remoteCode="";waitingForExit=false;
                        if(!host.IsVisible){host.Show();host.Activate();}
                        Guard(()=>{
                            store.Reload();ShowPage(0);
                            if(issue!=null&&!cancelledLan)Notice("LAN session ended",issue);
                        });
                    }));
                }
            }){IsBackground=true,Name="CBR2 LAN session"};
            worker.Start();
        }
        void CancelLan()
        {
            if(lan==null || cancelledLan)return;
            cancelledLan=true;
            lan.Cancel();
            Popup("Closing the room","Please wait while the connection closes.",164);
        }
#endif
    }
}

