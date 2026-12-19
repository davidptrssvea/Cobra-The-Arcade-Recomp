// CBR2 local-network Link Play. The game only sees its regular two-lane
// mapping. Each launcher owns one local cabinet and mirrors the other lane.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.IO.MemoryMappedFiles;
using System.Linq;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;

namespace CbrLauncher
{
    internal sealed class LanWire : IDisposable
    {
        public const int Port=8021;
        const string Alphabet="ABCDEFGHJKLMNPQRSTUVWXYZ23456789";
        static readonly byte[] Hello=Encoding.ASCII.GetBytes("CBR2-World-B/L1");
        const int Header=11, Max=2047;
        TcpListener server;
        TcpClient client;
        NetworkStream stream;
        HMACSHA256 tx,rx;
        uint sent,received;
        readonly object gate=new object();
        volatile bool cancelled;
        public bool Host {get; private set;}
        public bool Cards {get; private set;}
        public string Build {get; private set;}
        public int BoundPort {get; private set;}

        public static string GenerateCode()
        {
            var random=Nonce();
            string plain=new String(random.Take(20).Select(b=>Alphabet[b&31]).ToArray());
            return string.Join("-",Enumerable.Range(0,4).Select(n=>plain.Substring(n*5,5)));
        }
        public static string Normalize(string code)
        {
            var raw=(code??"").Trim().ToUpperInvariant().Replace(" ","").Replace("-","");
            if(raw.Length!=20 || raw.Any(c=>!Alphabet.Contains(c)))
                throw new ArgumentException("The code must be 20 characters long. Use the code shown on the host PC.");
            return raw;
        }
        public static IPAddress Address(string input)
        {
            input=(input??"").Trim();
            IPAddress a;
            if(!IPAddress.TryParse(input,out a) || a.AddressFamily!=AddressFamily.InterNetwork || a.ToString()!=input)
                throw new ArgumentException("Enter a local IPv4 address with four numbers.");
            var b=a.GetAddressBytes();
            if(b[0]==10 || (b[0]==192 && b[1]==168) ||
               (b[0]==172 && b[1]>=16 && b[1]<=31) || (b[0]==169 && b[1]==254) || IPAddress.IsLoopback(a))
                return a;
            throw new ArgumentException("Both players must be on a local network.");
        }
        public static string[] Adapters()
        {
            var result=new List<string>();
            foreach(var nic in NetworkInterface.GetAllNetworkInterfaces()) {
                if(nic.OperationalStatus!=OperationalStatus.Up || nic.NetworkInterfaceType==NetworkInterfaceType.Loopback)
                    continue;
                foreach(var unicast in nic.GetIPProperties().UnicastAddresses) {
                    if(unicast.Address.AddressFamily!=AddressFamily.InterNetwork)continue;
                    try {result.Add(Address(unicast.Address.ToString()).ToString());} catch(ArgumentException){}
                }
            }
            return result.Distinct().OrderBy(x=>x.StartsWith("169.254.",StringComparison.Ordinal)).ToArray();
        }
        static byte[] Nonce()
        {
            byte[] data=new byte[32];
            using(var rng=RandomNumberGenerator.Create())rng.GetBytes(data);
            return data;
        }
        static byte[] Sign(byte[] key,string label)
        {
            using(var mac=new HMACSHA256(key)) return mac.ComputeHash(Encoding.ASCII.GetBytes(label));
        }
        static bool Match(byte[] a,byte[] b)
        {
            if(a.Length!=b.Length)return false;
            int bits=0;for(int i=0;i<a.Length;i++)bits|=a[i]^b[i];return bits==0;
        }
        byte[] Read(int count)
        {
            var buf=new byte[count];
            Fill(buf,0,count);
            return buf;
        }
        void Fill(byte[] buf,int off,int count)
        {
            while(count>0) {
                int n=stream.Read(buf,off,count);
                if(n==0)throw new EndOfStreamException("The other player disconnected.");
                off+=n;count-=n;
            }
        }
        void SendBytes(byte[] buf){stream.Write(buf,0,buf.Length);}
        void CheckStop()
        {
            if(cancelled)throw new OperationCanceledException();
        }
        public LanWire(bool host,bool cards,string build)
        {
            if(string.IsNullOrEmpty(build) || build.Length>80)throw new ArgumentException("Invalid version.");
            Host=host;Cards=cards;Build=build;
        }
        public void Connect(string ip,string code,Action ready,int port=Port)
        {
            var address=Address(ip);
            byte[] secret=Encoding.ASCII.GetBytes(Normalize(code));
            try {
                if(Host) {
                    TcpListener listener;
                    lock(gate) {
                        CheckStop();
                        listener=server=new TcpListener(address,port);
                        server.ExclusiveAddressUse=true;
                        server.Start(1);
                        BoundPort=((IPEndPoint)server.LocalEndpoint).Port;
                    }
                    ready();
                    // Never hold gate while accepting. Stop() can interrupt the
                    // outstanding accept even if a pending connection disappears.
                    var accepting=listener.BeginAcceptTcpClient(null,null);
                    TcpClient accepted;
                    using(var done=accepting.AsyncWaitHandle) {
                        if(!done.WaitOne(180000))
                            throw new TimeoutException("No one joined within three minutes. Create a new room.");
                        accepted=listener.EndAcceptTcpClient(accepting);
                    }
                    lock(gate) {
                        if(cancelled){accepted.Close();throw new OperationCanceledException();}
                        client=accepted;
                        listener.Stop();server=null;
                    }
                    Address(((IPEndPoint)client.Client.RemoteEndPoint).Address.ToString());
                } else {
                    lock(gate) {CheckStop();client=new TcpClient(AddressFamily.InterNetwork);}
                    var open=client.BeginConnect(address,port,null,null);
                    using(var done=open.AsyncWaitHandle) {
                        if(!done.WaitOne(9000))throw new TimeoutException("The host did not respond within nine seconds.");
                        client.EndConnect(open);
                    }
                }
                CheckStop();
                client.NoDelay=true;
                client.SendTimeout=client.ReceiveTimeout=7000;
                stream=client.GetStream();
                Authenticate(secret);
            } catch {Cancel(); throw;}
            finally {Array.Clear(secret,0,secret.Length);}
        }

        // Prove possession of a fresh code in both directions. Each packet
        // is authenticated and ordered. No card files or filenames are sent.
        void Authenticate(byte[] secret)
        {
            byte[] ours=Nonce();
            SendBytes(Hello.Concat(ours).ToArray());
            if(!Match(Hello,Read(Hello.Length)))throw new IOException("Link Play versions do not match.");
            var theirs=Read(32);
            byte[] seed;
            using(var h=new HMACSHA256(secret))
                seed=h.ComputeHash(Hello.Concat(Host?ours:theirs).Concat(Host?theirs:ours).ToArray());
            if(!Host)SendBytes(Sign(seed,"join"));
            if(!Match(Read(32),Sign(seed,Host?"join":"host")))
                throw new IOException("Incorrect connection code. Generate a new code on the host PC and try again.");
            if(Host)SendBytes(Sign(seed,"host"));
            tx=new HMACSHA256(Sign(seed,Host?"P1":"P2"));rx=new HMACSHA256(Sign(seed,Host?"P2":"P1"));
            Array.Clear(seed,0,seed.Length);
            var compatible=Encoding.ASCII.GetBytes(Build);
            SendBytes(tx.ComputeHash(compatible));
            if(!Match(Read(32),rx.ComputeHash(compatible)))
                throw new IOException("Game versions do not match. Use the same release on both PCs.");
            var mode=new byte[]{(byte)(Cards?1:0)};
            SendBytes(mode.Concat(tx.ComputeHash(mode)).ToArray());
            var remote=Read(1);
            if(!Match(Read(32),rx.ComputeHash(remote)) || remote[0]!=mode[0])
                throw new IOException("Both players must use cards or both play without them.");
        }

        internal static void CheckPacket(byte[] buf,int n)
        {
            if(n<1 || n>Max || n>buf.Length || (n>1 && buf[0]!=0))throw new IOException("Invalid packet length.");
            byte sum=1;
            for(int i=1;i<n-1;i++)sum=unchecked((byte)(sum+buf[i]));
            if(buf[n-1]!=sum)throw new IOException("Game data checksum mismatch.");
        }
        // One writer, one reader. Tick 0 with no payload is a control frame.
        public void Send(int tick,int flags,byte[] buf,int n)
        {
            if(n>0)CheckPacket(buf,n);
            if(tick<0 || (tick==0)!=(n==0) || n<0 || flags<0 || flags>7)throw new IOException("Invalid frame.");
            byte[] data=new byte[Header+n+32];
            Buffer.BlockCopy(BitConverter.GetBytes(sent++),0,data,0,4);
            Buffer.BlockCopy(BitConverter.GetBytes(tick),0,data,4,4);
            data[8]=(byte)n;data[9]=(byte)(n>>8);data[10]=(byte)flags;
            if(n>0)Buffer.BlockCopy(buf,0,data,Header,n);
            Buffer.BlockCopy(tx.ComputeHash(data,0,Header+n),0,data,Header+n,32);
            SendBytes(data);
        }
        public int Receive(byte[] buf,out int tick,out int flags)
        {
            byte[] head=Read(Header);
            int n=head[8]+(head[9]<<8);
            tick=BitConverter.ToInt32(head,4);flags=head[10];
            if(BitConverter.ToUInt32(head,0)!=received++ || n>Max || n>buf.Length ||
               tick<0 || (tick==0)!=(n==0) || flags>7)
                throw new IOException("Unexpected frame from the other PC.");
            byte[] message=new byte[Header+n];
            Buffer.BlockCopy(head,0,message,0,Header);
            Fill(message,Header,n);
            if(!Match(rx.ComputeHash(message),Read(32)))throw new IOException("Invalid link signature.");
            if(n>0){Buffer.BlockCopy(message,Header,buf,0,n);CheckPacket(buf,n);}
            return n;
        }
        public void Cancel()
        {
            lock(gate) {
                if(cancelled)return;
                cancelled=true;
                if(server!=null)server.Stop();
                if(client!=null)client.Close();
            }
        }
        public void Dispose()
        {
            Cancel();
            if(tx!=null)tx.Dispose();
            if(rx!=null)rx.Dispose();
        }
    }

    internal sealed class LanRelay : IDisposable
    {
        // localpair.hpp: alignas(64) Lane{ 4 longs, uint64 pulse, Packet[2] }
        // Packet{ uint32 size, byte[2048] }. Mirror only complete game data.
        internal const int Lane=4160,Slot=2052,Sequence=4,Closed=8,Paused=12,Pulse=16;
        [DllImport("kernel32.dll")] static extern ulong GetTickCount64();
        [DllImport("winmm.dll")] static extern uint timeBeginPeriod(uint value);
        [DllImport("winmm.dll")] static extern uint timeEndPeriod(uint value);
        readonly LanWire wire;
        readonly int local,peer;
        readonly MemoryMappedFile file;
        readonly MemoryMappedViewAccessor view;
        readonly EventWaitHandle pause;
        readonly Thread sender,reader;
        readonly ManualResetEvent halt=new ManualResetEvent(false);
        volatile bool cancelled;
        public volatile string Error;
        public volatile bool PartnerClosed;
        int stopped;
        public int Sent {get; private set;}
        public int Received {get; private set;}
        public bool Stopped {get{return halt.WaitOne(0);}}
        public readonly string Token=Guid.NewGuid().ToString("N");
        public LanRelay(LanWire transport)
        {
            wire=transport;local=wire.Host?0:Lane;peer=Lane-local;
            file=MemoryMappedFile.CreateNew(@"Local\CBR2-v2-"+Token,2*Lane);
            try {
                view=file.CreateViewAccessor(0,2*Lane);
                pause=new EventWaitHandle(false,EventResetMode.AutoReset,@"Local\Pause-CBR2-Local-"+Token);
                view.Write(peer,Process.GetCurrentProcess().Id);
                view.Write(peer+Pulse,GetTickCount64());
                sender=new Thread(()=>Worker(WriteLoop)){IsBackground=true,Name="CBR2 LAN TX"};
                reader=new Thread(()=>Worker(ReadLoop)){IsBackground=true,Name="CBR2 LAN RX"};
            } catch {
                if(view!=null)view.Dispose();
                if(pause!=null)pause.Dispose();
                file.Dispose();halt.Dispose();throw;
            }
        }
        public void Start(){reader.Start();sender.Start();}
        // The native cabinet may close first (30 s at startup, 5 s during
        // play). A clean exit code and a closed lane do not distinguish a
        // timeout from a normal window close. Consult only this run's log
        // after the process has exited and flushed its final diagnostic.
        internal static string CabinetIssue(string root,int seat,DateTime startedUtc)
        {
            string path=Path.Combine(root,"duo","p"+seat,"play-errors.log");
            try {
                if(File.GetLastWriteTimeUtc(path)<startedUtc)return null;
                using(var file=new FileStream(path,FileMode.Open,FileAccess.Read,FileShare.ReadWrite|FileShare.Delete)) {
                    file.Position=Math.Max(0L,file.Length-16384L);
                    using(var reader=new StreamReader(file)) {
                        string line;
                        string prefix="[pair] PCB "+seat+" tick ";
                        while((line=reader.ReadLine())!=null) {
                            if(!line.StartsWith(prefix,StringComparison.Ordinal))continue;
                            if(line.EndsWith(" stopped (peer startup timeout)",StringComparison.Ordinal) ||
                               line.EndsWith(" tick 1 stopped (peer timeout)",StringComparison.Ordinal))
                                return "Player "+seat+" did not receive a reply within 30 seconds of startup. Start a new session.";
                            if(line.EndsWith(" stopped (peer timeout)",StringComparison.Ordinal) ||
                               line.EndsWith(" stopped (peer stalled)",StringComparison.Ordinal) ||
                               line.EndsWith(" stopped (pause heartbeat lost)",StringComparison.Ordinal))
                                return "The link for Player "+seat+" did not respond within five seconds. Start a new session.";
                        }
                    }
                }
            } catch(IOException) {} catch(UnauthorizedAccessException) {}
            return null;
        }
        // The native host checks the closed flag during play and during pause.
        // Give that path time to finish card/file writes before asking Windows
        // to close the window. A process handle may be released without killing it.
        internal static bool WaitGame(Func<int,bool> exited,Func<bool> disconnected,Action requestClose)
        {
            while(!exited(200)) {
                if(!disconnected())continue;
                if(exited(4000))return true;
                requestClose();
                return exited(6000);
            }
            return true;
        }
        internal static void CheckCabinet(ulong elapsed,ulong now,int step,ulong beat)
        {
            if(step==0 && elapsed>=60000)
                throw new TimeoutException("The local game did not start within one minute.");
            // A concurrent tick may have published a newer stamp since now
            // was sampled. Keep the subtraction unsigned and guarded.
            if(step>0 && beat!=0 && now>beat && now-beat>=10000)
                throw new TimeoutException("The local game stopped responding.");
        }
        int Read(int pos)
        {
            int value=view.ReadInt32(pos);
            Thread.MemoryBarrier();
            return value;
        }
        void Put(int pos,int value)
        {
            Thread.MemoryBarrier();
            view.Write(pos,value);
        }
        void End(string message)
        {
            if(Interlocked.Exchange(ref stopped,1)!=0)return;
            Error=message;
            cancelled=true;
            Put(peer+Closed,1);
            halt.Set();wire.Cancel();
        }
        void Worker(Action loop)
        {
            try {loop();End(null);}
            catch(Exception e) {
                if(!cancelled)End(Read(local+Closed)!=0?null:
                    (e is SocketException || e is IOException)?"Lost connection to the other player.":e.Message);
            }
        }
        void WriteLoop()
        {
            bool fineTimer=timeBeginPeriod(1)==0;
            try {
                byte[] packet=new byte[2048];
                ulong last=0,opened=GetTickCount64();
                int prev=-1;
                while(!cancelled) {
                    var current=GetTickCount64();
                    int step=Read(local+Sequence);
                    int flags=Read(local+Paused)==1?1:0;
                    if(!wire.Host && pause.WaitOne(0))flags|=2;
                    if(Read(local+Closed)!=0) {wire.Send(0,4,null,0);return;}
                    // An idle relay must not conceal a game that never started,
                    // or keep a paused peer alive forever after a local hang.
                    // The native host refreshes Pulse even while paused.
                    CheckCabinet(current-opened,current,step,view.ReadUInt64(local+Pulse));
                    if(step<Sent || step>Sent+2)throw new IOException("The local queue fell out of sync.");
                    if(step>Sent) {
                        int n=Sent+1;
                        int pos=local+24+(n&1)*Slot;
                        int length=Read(pos);
                        if(length<1 || length>2047)throw new IOException("Invalid game packet size.");
                        view.ReadArray(pos+4,packet,0,length);
                        wire.Send(n,flags,packet,length);
                        Sent=n;
                    } else if(flags!=prev || current-last>=250) {
                        wire.Send(0,flags,null,0);
                    } else {
                        halt.WaitOne(1);continue;
                    }
                    last=current;prev=flags&1;
                }
            } finally {if(fineTimer)timeEndPeriod(1);}
        }
        void ReadLoop()
        {
            byte[] packet=new byte[2048];
            while(!cancelled) {
                int tick,flags;
                int length=wire.Receive(packet,out tick,out flags);
                if(cancelled)return;
                if((flags&4)!=0){PartnerClosed=true;return;}
                if((flags&2)!=0) {
                    if(!wire.Host)throw new IOException("Invalid pause command.");
                    pause.Set();
                }
                if(wire.Host && (flags&1)!=0)throw new IOException("Invalid pause state.");
                view.Write(peer+Pulse,GetTickCount64());
                Put(peer+Paused,flags&1);
                if(length==0)continue;
                if(tick!=Received+1 || tick>Read(local+Sequence)+1)
                    throw new IOException("The players fell out of sync.");
                int pos=peer+24+(tick&1)*Slot;
                view.WriteArray(pos+4,packet,0,length);
                view.Write(pos,length);
                Put(peer+Sequence,tick);
                Received=tick;
            }
        }
        public void Dispose()
        {
            // The cabinet may signal Closed and exit before WriteLoop wakes.
            // Give the sender a bounded chance to publish the normal close frame.
            if(!Stopped && sender.IsAlive && Read(local+Closed)!=0)halt.WaitOne(250);
            End(null);
            if(sender.IsAlive)sender.Join();
            if(reader.IsAlive)reader.Join();
            view.Dispose();file.Dispose();pause.Dispose();halt.Dispose();
        }
    }
}

