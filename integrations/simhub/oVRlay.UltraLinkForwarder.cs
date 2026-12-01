using System;
using System.Globalization;
using System.Text;
using System.Threading;

namespace oVRlay.SimHubLeds
{
    // Independent of the LED frame: firmware can change UltraLink mode after
    // SimHub's host-side RGB output, and text has a much lower update rate.
    internal sealed class UltraLinkEncoder
    {
        public bool Enabled;
        public int Mode, Count;
        public readonly string[] Names=new string[8];
        public string Value;
    }

    internal sealed class UltraLinkSnapshot
    {
        public bool Available;
        public readonly UltraLinkEncoder[] Encoders={new UltraLinkEncoder(),new UltraLinkEncoder(),new UltraLinkEncoder()};
    }

    internal static class UltraLinkPacket
    {
        public const int Length=1704, HeaderLength=24, RecordLength=560;
        private static readonly byte[] Magic=Encoding.ASCII.GetBytes("OGULNK01");
        private static readonly UTF8Encoding StrictUtf8=new UTF8Encoding(false,true);

        public static byte[] Encode(UltraLinkSnapshot snapshot)
        {
            byte[] data=new byte[Length];
            Magic.CopyTo(data,0);WriteUInt32(data,12,7);WriteUInt32(data,16,snapshot.Available?1u:0u);WriteUInt32(data,20,3);
            if(!snapshot.Available)return data;
            for(int i=0;i<3;i++)
            {
                var encoder=snapshot.Encoders[i];
                if(!encoder.Enabled || encoder.Count<1 || encoder.Count>8 || encoder.Mode<1 || encoder.Mode>encoder.Count)continue;
                int offset=HeaderLength+i*RecordLength;
                data[offset]=1;data[offset+1]=(byte)encoder.Mode;data[offset+2]=(byte)encoder.Count;
                data[offset+3]=(byte)WriteText(data,offset+8,32,encoder.Value);
                for(int mode=0;mode<encoder.Count;mode++)
                {
                    int slot=offset+40+mode*65;
                    data[slot]=(byte)WriteText(data,slot+1,64,encoder.Names[mode]);
                }
            }
            return data;
        }

        // Bound before encoding and keep complete Unicode scalar values.
        private static int WriteText(byte[] destination,int offset,int maximum,string text)
        {
            if(string.IsNullOrEmpty(text))return 0;
            int written=0;
            for(int i=0;i<text.Length && written<maximum;i++)
            {
                char first=text[i];
                if(char.IsControl(first))first=' ';
                string scalar;
                if(char.IsHighSurrogate(first) && i+1<text.Length && char.IsLowSurrogate(text[i+1]))
                    scalar=new string(new[]{first,text[++i]});
                else scalar=char.IsSurrogate(first)?"?":first.ToString();
                int count=Encoding.UTF8.GetByteCount(scalar);
                if(written+count>maximum)break;
                written+=Encoding.UTF8.GetBytes(scalar,0,scalar.Length,destination,offset+written);
            }
            return written;
        }

        public static bool HasMagic(byte[] data)
        {
            if(data==null || data.Length<8)return false;
            for(int i=0;i<8;i++)if(data[i]!=Magic[i])return false;
            return true;
        }

        public static bool Valid(byte[] data)
        {
            if(!HasMagic(data) || data.Length!=Length || BitConverter.ToUInt32(data,12)!=7 ||
               BitConverter.ToUInt32(data,16)>1 || BitConverter.ToUInt32(data,20)!=3)return false;
            for(int i=0;i<3;i++)
            {
                int offset=HeaderLength+i*RecordLength;
                bool enabled=data[offset]==1;
                if(data[offset]>1 || (data[16]==0 && enabled) || data[offset+3]>32)return false;
                if(enabled && (data[offset+2]<1 || data[offset+2]>8 || data[offset+1]<1 || data[offset+1]>data[offset+2]))return false;
                if(!enabled && (data[offset+1]!=0 || data[offset+2]!=0 || data[offset+3]!=0))return false;
                for(int j=4;j<8;j++)if(data[offset+j]!=0)return false;
                if(!ValidText(data,offset+8,data[offset+3],32))return false;
                for(int mode=0;mode<8;mode++)
                {
                    int slot=offset+40+mode*65;
                    if(data[slot]>64 || ((!enabled || mode>=data[offset+2]) && data[slot]!=0) ||
                       !ValidText(data,slot+1,data[slot],64))return false;
                }
            }
            return true;
        }

        private static bool ValidText(byte[] data,int offset,int length,int capacity)
        {
            try { StrictUtf8.GetCharCount(data,offset,length); } catch(DecoderFallbackException) { return false; }
            for(int i=length;i<capacity;i++)if(data[offset+i]!=0)return false;
            return true;
        }

        internal static void WriteUInt32(byte[] data,int offset,uint value)
        { for(int i=0;i<4;i++)data[offset+i]=(byte)(value>>(i*8)); }
    }

    internal sealed class UltraLinkForwarder
    {
        private readonly Func<long> clock;
        private readonly Action<byte[]> sink;
        private readonly long interval,heartbeat;
        private readonly object gate=new object();
        private long previousRead,lastSent;
        private bool hasRead;
        private uint sequence;
        private byte[] previous;
        public bool Available {get;private set;}
        public string LastError {get;private set;}

        public UltraLinkForwarder(Func<long> clock,long frequency,Action<byte[]> sink)
        {
            this.clock=clock;this.sink=sink;
            interval=Math.Max(1,(frequency+19)/20);heartbeat=Math.Max(1,frequency);
        }

        public bool TryPublish(Func<UltraLinkSnapshot> read)
        {
            if(!Monitor.TryEnter(gate))return false;
            try
            {
                long now=clock();
                if(hasRead && now-previousRead<interval)return false;
                previousRead=now;hasRead=true;
                var snapshot=read();
                // A changing mode is sampled again on the next bounded tick.
                if(snapshot==null)return false;
                byte[] packet=UltraLinkPacket.Encode(snapshot);
                Available=snapshot.Available;
                bool changed=previous==null;
                if(!changed)for(int i=12;i<packet.Length;i++)if(packet[i]!=previous[i]){changed=true;break;}
                if(!changed && now-lastSent<heartbeat)return false;
                uint next=unchecked(sequence+1);
                UltraLinkPacket.WriteUInt32(packet,8,next);sink(packet);
                sequence=next;previous=packet;lastSent=now;LastError=null;
                return true;
            }
            catch(Exception ex){LastError=ex.Message;return false;}
            finally{Monitor.Exit(gate);}
        }
    }

    internal sealed class UltraLinkPropertySource
    {
        public const string Prefix="SimOsCompanionDeviceExtension.simOS.UL.";
        private readonly Func<string,object> get;
        private readonly Func<long> clock;
        private readonly long frequency;
        private readonly string[][] valueProperties;
        private readonly string[] encoders={Prefix+"Encoder1.",Prefix+"Encoder2.",Prefix+"Encoder3."};
        private readonly string[][] savedNames={new string[8],new string[8],new string[8]};
        private readonly int[] savedCounts=new int[3];
        private long namesAt;
        private bool haveNames;

        public UltraLinkPropertySource(Func<string,object> get,Func<long> clock,long frequency,string[][] values)
        { this.get=get;this.clock=clock;this.frequency=frequency;valueProperties=values; }

        public UltraLinkSnapshot Read(bool enabled,bool valuesAvailable=true)
        {
            var snapshot=new UltraLinkSnapshot();
            if(!enabled)return snapshot;
            int count=ReadInteger(Prefix+"EncoderCount");
            if(count!=3){haveNames=false;return snapshot;}
            object master=ReadProperty(Prefix+"MasterEnabled");
            if(!(master is bool)){haveNames=false;return snapshot;}
            snapshot.Available=true;
            if(!IsTrue(master))return snapshot;
            long now=clock();
            bool refresh=!haveNames || now-namesAt>=frequency;
            for(int i=0;i<3;i++)
            {
                var result=snapshot.Encoders[i];
                if(!IsTrue(ReadProperty(encoders[i]+"Enabled")))continue;
                int mode=ReadInteger(encoders[i]+"ModeIndex"),modes=ReadInteger(encoders[i]+"ModeCount");
                if(mode<1 || mode>modes || modes>8)continue;
                if(refresh || savedCounts[i]!=modes)
                {
                    for(int j=0;j<8;j++)savedNames[i][j]=ReadProperty(encoders[i]+"Mode"+(j+1)+"Name") as string;
                    savedCounts[i]=modes;
                }
                Array.Copy(savedNames[i],result.Names,8);
                string current=ReadProperty(encoders[i]+"ModeName") as string;
                if(!string.IsNullOrWhiteSpace(current))result.Names[mode-1]=current;
                string property=i<valueProperties.Length && valueProperties[i]!=null && mode<=valueProperties[i].Length ? valueProperties[i][mode-1] : null;
                result.Value=valuesAvailable?ReadValue(property):null;
                if(mode!=ReadInteger(encoders[i]+"ModeIndex") || modes!=ReadInteger(encoders[i]+"ModeCount") ||
                   !IsTrue(ReadProperty(encoders[i]+"Enabled")))return null;
                result.Enabled=true;result.Mode=mode;result.Count=modes;
            }
            if(!IsTrue(ReadProperty(Prefix+"MasterEnabled")) || ReadInteger(Prefix+"EncoderCount")!=3)return null;
            if(refresh){haveNames=true;namesAt=now;}
            return snapshot;
        }

        private object ReadProperty(string name)
        { try{return get(name);}catch(Exception){return null;} }

        private int ReadInteger(string name)
        {
            object value=ReadProperty(name);
            if(value==null)return 0;
            try
            {
                double number=Convert.ToDouble(value,CultureInfo.InvariantCulture);
                return number>=0 && number<=8 && number==Math.Floor(number)?(int)number:0;
            }
            catch(Exception){return 0;}
        }

        private static bool IsTrue(object value)
        { return value is bool && (bool)value; }

        private string ReadValue(string property)
        {
            property=NormalizeProperty(property);
            if(property.Length==0)return null;
            object value=ReadProperty(property);
            if(value==null)return null;
            if(value is string)return (string)value;
            if(value is bool)return (bool)value?"On":"Off";
            if(value is double && (double.IsNaN((double)value)||double.IsInfinity((double)value)))return null;
            if(value is float && (float.IsNaN((float)value)||float.IsInfinity((float)value)))return null;
            TypeCode type=Type.GetTypeCode(value.GetType());
            if(type<TypeCode.SByte || type>TypeCode.Decimal)return null;
            var number=value as IFormattable;
            try{return number==null?null:number.ToString("0.##",CultureInfo.InvariantCulture);}
            catch(FormatException){return null;}
        }

        public static string NormalizeProperty(string property)
        {
            if(string.IsNullOrWhiteSpace(property) || property.Length>258)return string.Empty;
            property=property.Trim();
            if(property.Length>=2 && property[0]=='[' && property[property.Length-1]==']')property=property.Substring(1,property.Length-2).Trim();
            if(property.Length>256)return string.Empty;
            foreach(char c in property)if(char.IsControl(c))return string.Empty;
            return property;
        }
    }
}
