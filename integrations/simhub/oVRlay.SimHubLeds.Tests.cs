using System;
using System.Collections.Generic;
using System.Drawing;
using System.Text;
using System.Threading;
using oVRlay.SimHubLeds;

internal static class LedTests
{
    private static void Check(bool condition, string message)
    {
        if (!condition) throw new Exception(message);
    }

    private static Color[] Colors()
    {
        Color[] colors = new Color[88];
        colors[0] = Color.FromArgb(18, 52, 86);
        colors[1] = Color.FromArgb(255, 0, 128);
        colors[87] = Color.FromArgb(171, 205, 239);
        return colors;
    }

    public static int Main()
    {
        try
        {
            ModelRouting();
            UltraLinkQueue();
            UltraLinkProperties();
            UltraLinkThrottle();
            long now = 0;
            var sent = new List<byte[]>();
            var forwarder = new LedForwarder(delegate { return now; }, 9000, sent.Add);
            Check(forwarder.TryPublish(Colors), "First complete LED frame must be emitted.");
            Check(sent.Count == 1 && sent[0].Length == 280, "Frame must be exactly 280 bytes.");
            byte[] packet = sent[0];
            Check(Encoding.ASCII.GetString(packet, 0, 8) == "AGLED001", "Receiver magic is invalid.");
            Check(packet[8] == 1 && packet[9] == 0 && packet[10] == 0 && packet[11] == 0,
                "Sequence must start at one, little endian.");
            Check(packet[12] == 88 && packet[13] == 0 && packet[14] == 0 && packet[15] == 0,
                "LED count must be 88, little endian.");
            Check(packet[16] == 18 && packet[17] == 52 && packet[18] == 86 &&
                packet[19] == 255 && packet[20] == 0 && packet[21] == 128 &&
                packet[277] == 171 && packet[278] == 205 && packet[279] == 239,
                "RGB channels and physical first/last LED positions must be preserved.");

            now = 99;
            Check(!forwarder.TryPublish(delegate { throw new Exception("Must not evaluate throttled colors"); }),
                "Frame before the 90 Hz interval must be skipped.");
            now = 100;
            Check(forwarder.TryPublish(Colors) && sent[1][8] == 2,
                "Next frame at 90 Hz boundary must advance sequence.");
            now = 200;
            Check(!forwarder.TryPublish(delegate { return new Color[87]; }), "Partial frames must be rejected.");
            now = 300;
            Check(!forwarder.TryPublish(delegate { throw new InvalidOperationException("Disconnected"); }),
                "Provider failures must not escape to SimHub.");
            Check(sent.Count == 2, "Invalid colors must never produce a packet.");
            now = 400;
            Check(forwarder.TryPublish(Colors) && sent[2][8] == 3 && forwarder.LastError == null,
                "A provider must recover after a failed frame without a sequence gap.");

            bool fail = true;
            var recovering = new LedForwarder(delegate { return now; }, 9000,
                delegate(byte[] data) { if (fail) throw new InvalidOperationException("Queue closed"); sent.Add(data); });
            Check(!recovering.TryPublish(Colors), "Transport failure must not escape to SimHub.");
            fail = false;
            now += 100;
            Check(recovering.TryPublish(Colors), "Transport must recover on the next frame.");

            now = 500;
            var boundary = new LedForwarder(delegate { return now; }, 9000, sent.Add);
            for (int i = 0; i < 256; ++i) { now += 100; Check(boundary.TryPublish(Colors), "Sequence fixture failed."); }
            packet = sent[sent.Count - 1];
            Check(packet[8] == 0 && packet[9] == 1 && packet[10] == 0 && packet[11] == 0,
                "Sequence must carry into the second little-endian byte.");

            using (var entered = new ManualResetEvent(false))
            using (var release = new ManualResetEvent(false))
            {
                var concurrent = new LedForwarder(delegate { return now; }, 9000, sent.Add);
                var first = new Thread(delegate()
                {
                    concurrent.TryPublish(delegate { entered.Set(); release.WaitOne(1000); return Colors(); });
                });
                first.Start();
                Check(entered.WaitOne(1000), "First callback did not enter the color provider.");
                bool overlappingResult = true;
                var second = new Thread(delegate() { overlappingResult = concurrent.TryPublish(Colors); });
                second.Start();
                try
                {
                    Check(second.Join(250), "Overlapping LED callbacks must never block.");
                    Check(!overlappingResult, "An overlapping callback must drop its frame.");
                }
                finally { release.Set(); first.Join(1000); second.Join(1000); }
            }
            Console.WriteLine("PASS: LED routing/90Hz/recovery; UltraLink wire bounds/Unicode/20Hz/coherency/cache/heartbeat, explicit values and independent queues.");
            return 0;
        }
        catch (Exception ex)
        {
            Console.Error.WriteLine("FAIL: " + ex.Message);
            return 1;
        }
    }

    private static void ModelRouting()
    {
        long now=0;
        var queued=new LatestModelFrames();
        int[] counts={88,86,62,76,66,63,74,45};
        for(int model=1;model<=counts.Length;++model)
        {
            int id=model,count=counts[model-1];
            var forwarder=new LedForwarder(delegate{return now;},9000,queued.Put,id,count);
            Color[] colors=new Color[count];
            for(int i=0;i<count;++i) colors[i]=Color.FromArgb(id,i,255-i);
            Check(forwarder.TryPublish(delegate{return colors;}),"Each model publishes independently.");
            now+=100;
            colors[0]=Color.FromArgb(id,231,0);
            Check(forwarder.TryPublish(delegate{return colors;}),"Latest same-model snapshot replaces earlier output.");
        }
        for(int model=1;model<=counts.Length;++model)
        {
            byte[] packet=queued.Take(model-1);
            Check(packet!=null && packet.Length==20+counts[model-1]*3,"Other model packets must not evict each other.");
            Check(Encoding.ASCII.GetString(packet,0,8)=="OVRLED02" && BitConverter.ToUInt32(packet,16)==model,"Model identity must travel with the physical colors.");
            Check(BitConverter.ToUInt32(packet,8)==2 && BitConverter.ToUInt32(packet,12)==counts[model-1],"Each sequence/count is independent.");
            Check(packet[20]==model && packet[21]==231 && packet[packet.Length-2]==counts[model-1]-1,"Preserve first/last physical RGB.");
            Check(queued.Take(model-1)==null,"A sent model snapshot is not repeated.");
        }
        bool rejected=false;
        try{queued.Put(new byte[1]);}catch(ArgumentException){rejected=true;}
        Check(rejected,"Malformed internal packets cannot select an arbitrary queue.");
    }

    private static void UltraLinkQueue()
    {
        var frames=new LatestModelFrames();
        byte[] labels=new byte[1704];
        Encoding.ASCII.GetBytes("OGULNK01").CopyTo(labels,0);
        labels[8]=1;labels[12]=7;labels[16]=1;labels[20]=3;
        labels[24]=1;labels[25]=2;labels[26]=3;
        labels[24+40]=2;labels[24+41]=(byte)'T';labels[24+42]=(byte)'C';
        frames.Put(labels);
        Check(object.ReferenceEquals(frames.Take(8),labels),"UltraLink names need a separate latest-frame slot.");
        var rgb=new byte[20+74*3];Encoding.ASCII.GetBytes("OVRLED02").CopyTo(rgb,0);rgb[8]=1;rgb[12]=74;rgb[16]=7;
        frames.Put(labels);frames.Put(rgb);
        Check(frames.Take(6)==rgb && frames.Take(8)==labels,"Artemis RGB and mode names must not evict each other.");
        labels[24+40]=65;
        bool rejected=false;try{frames.Put(labels);}catch(ArgumentException){rejected=true;}
        Check(rejected,"Overlong mode label rejected.");
        labels[24+40]=1;labels[24+41]=255;labels[24+42]=0;
        Check(!UltraLinkPacket.Valid(labels),"Malformed UTF8 rejected.");
        var snapshot=new UltraLinkSnapshot {Available=true};var encoder=snapshot.Encoders[0];
        encoder.Enabled=true;encoder.Count=8;encoder.Mode=8;
        encoder.Names[0]=new string('a',63)+"é";
        encoder.Names[1]=new string('b',60)+"\ud83c\udfc1"+"Q";
        encoder.Names[2]="TC\n1\0";encoder.Names[7]="BB";encoder.Value=new string('x',31)+"é";
        labels=UltraLinkPacket.Encode(snapshot);
        Check(UltraLinkPacket.Valid(labels) && labels.Length==1704,"Bounded Unicode encoder emits a valid fixed packet.");
        Check(labels[64]==63 && labels[129]==64 && labels[194]==5 && labels[27]==31,"UTF8 limits cannot split multibyte characters or surrogate pairs.");
        Check(labels[194+3]==(byte)' ' && labels[194+5]==(byte)' ',"Control characters are replaced before rendering.");
        for(int i=1;i<3;i++)for(int j=0;j<560;j++)Check(labels[24+i*560+j]==0,"Disabled encoders leave no stale names/value.");
        snapshot.Available=false;labels=UltraLinkPacket.Encode(snapshot);
        for(int i=24;i<labels.Length;i++)Check(labels[i]==0,"Unavailable source clears every name and value.");
    }

    private static void UltraLinkProperties()
    {
        long now=0;int nameReads=0;
        var values=new Dictionary<string,object>();
        string prefix=UltraLinkPropertySource.Prefix;
        values[prefix+"EncoderCount"]=3;values[prefix+"MasterEnabled"]=true;
        for(int i=1;i<=3;i++)
        {
            string key=prefix+"Encoder"+i+".";
            values[key+"Enabled"]=true;values[key+"ModeCount"]=3;values[key+"ModeIndex"]=2;values[key+"ModeName"]="BIAS";
            for(int j=1;j<=8;j++)values[key+"Mode"+j+"Name"]="Mode "+j;
        }
        values["DataCorePlugin.GameData.NewData.BrakeBias"]=54.236;
        var paths=new[]{new string[8],new string[8],new string[8]};
        paths[0][1]="[DataCorePlugin.GameData.NewData.BrakeBias]";
        Func<string,object> get=delegate(string key){if(key.Contains("Mode") && key.EndsWith("Name") && !key.EndsWith("ModeName"))nameReads++;object value;return values.TryGetValue(key,out value)?value:null;};
        var source=new UltraLinkPropertySource(get,delegate{return now;},1000,paths);
        var snapshot=source.Read(true);
        Check(snapshot.Available && snapshot.Encoders[0].Names[1]=="BIAS" && snapshot.Encoders[0].Names[0]=="Mode 1","Current mode name overrides the saved slot; all mode names are copied.");
        Check(snapshot.Encoders[0].Value=="54.24" && snapshot.Encoders[1].Value==null,"Only explicitly mapped properties produce invariant values.");
        Check(nameReads==24,"Fetch each saved name once.");
        now=50;values[prefix+"Encoder1.ModeName"]="BRAKE BIAS";
        snapshot=source.Read(true);
        Check(nameReads==24 && snapshot.Encoders[0].Names[1]=="BRAKE BIAS","Unchanged saved names stay cached while current names remain live.");
        now=1000;source.Read(true);Check(nameReads==48,"Saved names refresh no more than once a second.");
        Check(source.Read(true,false).Encoders[0].Value==null,"Game values disappear outside a running game.");
        values["DataCorePlugin.GameData.NewData.BrakeBias"]=double.NaN;
        Check(source.Read(true).Encoders[0].Value==null,"Nonfinite telemetry must not appear on the wheel.");
        values["DataCorePlugin.GameData.NewData.BrakeBias"]=new object();
        Check(source.Read(true).Encoders[0].Value==null,"Unsupported property types preserve the label and omit the value.");
        values.Remove("DataCorePlugin.GameData.NewData.BrakeBias");
        Check(source.Read(true).Encoders[0].Value==null,"Missing property falls back to name only.");
        values[prefix+"Encoder1.Enabled"]=false;
        Check(!source.Read(true).Encoders[0].Enabled,"Stale Companion status clears the affected encoder.");
        values[prefix+"MasterEnabled"]=false;
        snapshot=source.Read(true);Check(snapshot.Available && !snapshot.Encoders[1].Enabled,"Master off clears every encoder.");
        values.Remove(prefix+"EncoderCount");Check(!source.Read(true).Available,"Missing Companion clears the stream.");
        Check(!source.Read(false).Available,"User can disable mode sync independently.");
        values[prefix+"MasterEnabled"]=true;values[prefix+"EncoderCount"]=3;values[prefix+"Encoder1.Enabled"]=true;
        int reads=0;
        var racing=new UltraLinkPropertySource(delegate(string key){if(key==prefix+"Encoder1.ModeIndex")return ++reads==1?1:2;return get(key);},delegate{return now;},1000,paths);
        Check(racing.Read(true)==null,"A mode switch halfway through the snapshot cannot publish mismatched label/value.");
    }

    private static void UltraLinkThrottle()
    {
        long now=0;int reads=0;var sent=new List<byte[]>();
        var snapshot=new UltraLinkSnapshot {Available=true};var encoder=snapshot.Encoders[0];
        encoder.Enabled=true;encoder.Mode=1;encoder.Count=2;encoder.Names[0]="TC";encoder.Names[1]="BB";
        var forwarder=new UltraLinkForwarder(delegate{return now;},1000,sent.Add);
        Func<UltraLinkSnapshot> read=delegate{reads++;return snapshot;};
        Check(forwarder.TryPublish(read) && sent.Count==1 && sent[0][8]==1,"First mode packet publishes immediately.");
        now=49;Check(!forwarder.TryPublish(read) && reads==1,"20Hz gate avoids even querying SimHub too often.");
        now=50;Check(!forwarder.TryPublish(read) && reads==2,"Unchanged names do not generate UDP traffic.");
        now=100;encoder.Mode=2;encoder.Value="54.2";
        Check(forwarder.TryPublish(read) && sent[1][8]==2,"Changed selected mode/value publishes on next bounded tick.");
        now=1099;Check(!forwarder.TryPublish(read),"Do not heartbeat early.");
        now=1150;Check(forwarder.TryPublish(read) && sent[2][8]==3,"One-second heartbeat keeps a static label alive.");
        now=1200;snapshot.Available=false;
        Check(forwarder.TryPublish(read) && sent[3][16]==0,"Loss of Companion publishes an immediate empty snapshot.");
        var recovering=new UltraLinkForwarder(delegate{return now;},1000,delegate(byte[] packet){throw new InvalidOperationException("closed");});
        Check(!recovering.TryPublish(read) && recovering.LastError=="closed","A closed sender cannot throw into SimHub.");
    }
}
