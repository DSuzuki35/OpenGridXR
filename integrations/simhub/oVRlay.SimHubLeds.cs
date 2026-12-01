using System;
using System.Diagnostics;
using System.Drawing;
using System.Linq;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Media;
using System.Windows.Threading;
using BA63Driver.Mapper;
using GameReaderCommon;
using SimHub.Plugins;
using SimHub.Plugins.Devices;
using SimHub.Plugins.OutputPlugins.GraphicalDash.LedModules;
using SimHub.Plugins.OutputPlugins.GraphicalDash.PSE;

[assembly: AssemblyTitle("OpenGrid XR SimHub Lights")]
[assembly: AssemblyVersion("1.5.0.0")]
[assembly: AssemblyFileVersion("1.5.0.0")]

namespace oVRlay.SimHubLeds
{
    public sealed class ObserverSettings
    {
        public bool Enabled { get; set; }
        public bool[] VirtualModels { get; set; }
        public bool UltraLinkLabelsEnabled { get; set; }
        public string[][] UltraLinkValueProperties { get; set; }
        public ObserverSettings()
        {
            Enabled=true;VirtualModels=new bool[8];UltraLinkLabelsEnabled=true;
            UltraLinkValueProperties=new[]{new string[8],new string[8],new string[8]};
        }
    }

    [PluginName("OpenGrid XR Lights")]
    [PluginAuthor("OpenGrid XR · based on oVRlay")]
    [PluginDescription("Mirrors matching wheel LEDs or runs separate virtual wheel effects without hardware.")]
    public sealed class LedObserverPlugin : IPlugin, IDataPlugin, IWPFSettingsV2
    {
        private sealed class ModelSpec
        {
            public readonly int Id, Count;
            public readonly string Name;
            public readonly string[] TypeIds;
            public ModelSpec(int id,string name,int count,params string[] typeIds)
            { Id=id;Name=name;Count=count;TypeIds=typeIds; }
            public bool Matches(string typeId)
            { return TypeIds.Any(id=>string.Equals(id,typeId,StringComparison.OrdinalIgnoreCase)); }
        }
        private sealed class ActiveDevice
        {
            public ModelSpec Spec;
            public LedModuleDevice Module;
            public ILedDeviceManager Driver;
            public LedForwarder Forwarder;
            public long LastFrame;
        }
        // Verified against the installed GSI/Ascher registries and physical mappers.
        private static readonly ModelSpec[] Models={
            new ModelSpec(1,"Hyper P1",88,"8562E400-8AC8-4A35-98B2-AD05B17339DD","66D962E7-17D7-41EF-98F3-6444689CCB57"),
            new ModelSpec(2,"Hyper SL",86,"9BFB0C71-BAC9-4442-95E0-A2B3C9914401"),
            new ModelSpec(3,"GXL V2",62,"DEC2C70A-4AA1-4E78-A022-2EEFE13C8A9A"),
            new ModelSpec(4,"GT-MAX 32",76,"F3D8503D-9234-4A44-B842-802C9A8552ED","3805B7BC-0587-4458-9AB9-0B9BDCD25377"),
            new ModelSpec(5,"FPE2",66,"EFC17674-559A-44DB-8D24-C6CFD203384D"),
            new ModelSpec(6,"Ascher Artura Ultimate",63,"FB95779F-C045-42C0-9D04-C1B3861796EB"),
            new ModelSpec(7,"Artemis",74,"d5a62d4f-3652-4829-a6a8-2050589abc2f_Embedded","d5a62d4f-3652-4829-a6a8-2050589abc2f_UserProject"),
            new ModelSpec(8,"X29+ (experimental)",45)
        };
        private ObserverSettings settings;
        private volatile bool stopped = true;
        private volatile bool enabled;
        private volatile string status = "Not started.";
        private volatile string startupError;
        private volatile ActiveDevice[] activeDevices=new ActiveDevice[0];
        private LocalUdpSender sender;
        private volatile LedForwarder[] forwarders;
        private volatile UltraLinkForwarder ultraLink;
        private UltraLinkPropertySource ultraLinkSource;
        private volatile bool ultraLinkEnabled;
        private long nextBind;
        private readonly object lifecycleGate = new object();

        public PluginManager PluginManager { get; set; }
        public string LeftMenuTitle { get { return "OpenGrid XR Lights"; } }
        public ImageSource PictureIcon { get { return null; } }

        public void Init(PluginManager pluginManager)
        {
            PluginManager = pluginManager;
            VirtualWheelModes.SetMask(0);
            settings = this.ReadCommonSettings<ObserverSettings>("GeneralSettings", delegate { return new ObserverSettings(); });
            var modes=settings.VirtualModels;
            Array.Resize(ref modes,Models.Length);
            settings.VirtualModels=modes;
            var valueProperties=settings.UltraLinkValueProperties;
            Array.Resize(ref valueProperties,3);
            for(int i=0;i<3;i++)
            {
                var row=valueProperties[i];Array.Resize(ref row,8);
                for(int j=0;j<8;j++)row[j]=UltraLinkPropertySource.NormalizeProperty(row[j]);
                valueProperties[i]=row;
            }
            settings.UltraLinkValueProperties=valueProperties;
            ultraLinkEnabled=settings.UltraLinkLabelsEnabled;
            enabled = settings.Enabled;
            stopped = false;
            status = enabled ? "Waiting for supported wheels." : "Light mirroring is off.";
            try
            {
                string error = CompatibilityError();
                if (error != null) { startupError = status = error; return; }
                sender = new LocalUdpSender();
                forwarders=Models.Select(spec=>new LedForwarder(Stopwatch.GetTimestamp,Stopwatch.Frequency,
                    sender.Queue,spec.Id,spec.Count)).ToArray();
                ultraLinkSource=new UltraLinkPropertySource(pluginManager.GetPropertyValue,
                    Stopwatch.GetTimestamp,Stopwatch.Frequency,valueProperties);
                ultraLink=new UltraLinkForwarder(Stopwatch.GetTimestamp,Stopwatch.Frequency,sender.Queue);
                ApplyVirtualModes();
            }
            catch (Exception ex) { startupError = status = "Observer unavailable: " + ex.Message; }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private static string CompatibilityError()
        {
            if (typeof(LedModuleDevice).GetMethod("GetLastState", Type.EmptyTypes) == null ||
                typeof(LedModuleDevice).GetMethod("GetMapper", Type.EmptyTypes) == null ||
                typeof(ILedDeviceManager).GetEvent("AfterDisplay") == null ||
                typeof(ILedDeviceManager).GetProperty("LastState") == null ||
                typeof(ILedDeviceManager).GetMethod("GetPhysicalMapper", Type.EmptyTypes) == null ||
                typeof(ILedDeviceManager).GetMethod("Display") == null ||
                typeof(ILedDeviceManager).GetMethod("Display").GetParameters().Length != 12 ||
                typeof(IPhysicalMapper).GetMethod("GetColor", new[] { typeof(int), typeof(LedDeviceState), typeof(bool) }) == null)
                return "This SimHub LED API is incompatible. Rebuild the observer for your installed SimHub version.";
            return null;
        }

        public void DataUpdate(PluginManager pluginManager, ref GameData data)
        {
            if (stopped) return;
            var labels=ultraLink;
            bool gameRunning=data.GameRunning;
            if(labels!=null)labels.TryPublish(delegate{return ultraLinkSource.Read(ultraLinkEnabled,gameRunning);});
            if (!enabled)
            {
                lock (lifecycleGate)
                {
                    if (!enabled)
                    {
                        Unbind();
                        status = "Light mirroring is off.";
                    }
                }
                return;
            }
            if (forwarders == null) { if (startupError != null) status = startupError; return; }
            long now = Stopwatch.GetTimestamp();
            if (now < System.Threading.Interlocked.Read(ref nextBind)) return;
            lock (lifecycleGate)
            {
                if (stopped || !enabled || forwarders == null) return;
                System.Threading.Interlocked.Exchange(ref nextBind, now + Stopwatch.Frequency);
                try
                {
                    BindExistingDevices(pluginManager);
                    if (sender.LastError != null) status = sender.LastError;
                    else
                    {
                        var active=activeDevices;
                        status=active.Length==0 ? (settings.VirtualModels.Any(value=>value) ?
                            "Waiting for virtual LED output. Add and enable the matching OpenGrid XR virtual device in SimHub Devices." :
                            "Waiting for a connected wheel in SimHub Devices.") :
                            string.Join("; ",active.Select(binding=>binding.Spec.Name+
                                (binding.Driver is VirtualLedManager ? " (virtual)" : " (connected)")+
                                (now-System.Threading.Interlocked.Read(ref binding.LastFrame)<=Stopwatch.Frequency ?
                                " - "+binding.Spec.Count+" live LEDs" : " - waiting for LED output")));
                    }
                }
                catch (Exception ex)
                {
                    Unbind();
                    status = "Waiting for compatible wheels: " + ex.Message;
                }
            }
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private void BindExistingDevices(PluginManager pluginManager)
        {
            DevicesPlugin devices=pluginManager.GetPlugin<DevicesPlugin>();
            if(devices==null) {Unbind();status="Enable SimHub's Devices feature to mirror wheel lights.";return;}
            var previous=activeDevices;
            var candidates=devices.GetDevices()
                .Where(d=>d.Enabled && !d.Suspended && d.DeviceDescriptor!=null)
                .SelectMany(d=>d.GetInstances<LedModuleDevice>().Select(m=>new{Device=d,Module=m}))
                .Where(x=>x.Module.ledModuleSettings!=null && x.Module.ledModuleSettings.IsEnabled &&
                    x.Module.ledModuleSettings.DeviceDriver!=null && x.Module.ledModuleSettings.DeviceDriver.IsConnected())
                .ToList();
            var next=new System.Collections.Generic.List<ActiveDevice>();
            foreach(var spec in Models)
            {
                var old=previous.FirstOrDefault(binding=>binding.Spec.Id==spec.Id);
                bool virtualMode=settings.VirtualModels[spec.Id-1];
                var selected=candidates.Where(x=>virtualMode ?
                    string.Equals(x.Device.DeviceDescriptor.DeviceTypeID,VirtualWheelModel.All[spec.Id-1].VirtualId,StringComparison.Ordinal) :
                    spec.Matches(x.Device.DeviceDescriptor.DeviceTypeID))
                    .OrderByDescending(x=>old!=null && object.ReferenceEquals(x.Module,old.Module))
                    .ThenBy(x=>x.Device.InstanceId).FirstOrDefault();
                if(selected==null) continue;
                ILedDeviceManager manager=selected.Module.ledModuleSettings.DeviceDriver;
                IPhysicalMapper mapper=manager.GetPhysicalMapper();
                if(mapper==null || mapper.GetPhysicalLedCount()!=spec.Count) continue;
                if(old!=null && object.ReferenceEquals(old.Driver,manager) && object.ReferenceEquals(old.Module,selected.Module))
                    next.Add(old);
                else next.Add(new ActiveDevice{Spec=spec,Module=selected.Module,Driver=manager,Forwarder=forwarders[spec.Id-1]});
            }
            // Publish a complete immutable binding snapshot before accepting new callbacks.
            activeDevices=next.ToArray();
            foreach(var old in previous) if(!next.Contains(old)) old.Driver.AfterDisplay-=OnAfterDisplay;
            foreach(var binding in next) if(Array.IndexOf(previous,binding)<0) binding.Driver.AfterDisplay+=OnAfterDisplay;
        }

        private void OnAfterDisplay(object eventSender,EventArgs args)
        {
            if(stopped || !enabled) return;
            var binding=Array.Find(activeDevices,b=>object.ReferenceEquals(b.Driver,eventSender));
            if(binding==null) return;
            try
            {
                if(binding.Forwarder.TryPublish(delegate{return ReadPhysicalColors(binding);}))
                    System.Threading.Interlocked.Exchange(ref binding.LastFrame,Stopwatch.GetTimestamp());
            }
            catch(Exception ex) {status="LED observer paused: "+ex.Message;}
        }

        [MethodImpl(MethodImplOptions.NoInlining)]
        private System.Drawing.Color[] ReadPhysicalColors(ActiveDevice binding)
        {
            if(stopped || !enabled || Array.IndexOf(activeDevices,binding)<0 || !binding.Driver.IsConnected()) return null;
            // The completed state and mapping belong to this same physical device.
            LedDeviceState state=binding.Driver.LastState;
            IPhysicalMapper mapper=binding.Driver.GetPhysicalMapper();
            if(state==null || mapper==null || mapper.GetPhysicalLedCount()!=binding.Spec.Count) return null;
            var colors=new System.Drawing.Color[binding.Spec.Count];
            for(int i=0;i<colors.Length;++i) colors[i]=mapper.GetColor(i,state,false);
            return colors;
        }

        private void Unbind()
        {
            var previous=activeDevices;
            activeDevices=new ActiveDevice[0];
            foreach(var binding in previous)
                try{binding.Driver.AfterDisplay-=OnAfterDisplay;}catch(Exception){}
        }

        private void ApplyVirtualModes()
        {
            int mask=0;
            if(enabled && !stopped && forwarders!=null)
                for(int i=0;i<Models.Length;++i) if(settings.VirtualModels[i]) mask|=1<<i;
            VirtualWheelModes.SetMask(mask);
        }

        private void SaveSettings()
        {
            try { this.SaveCommonSettings("GeneralSettings",settings); }
            catch(Exception) { status="Setting changed for this session; it could not be saved."; }
        }

        public Control GetWPFSettingsControl(PluginManager pluginManager)
        {
            var panel = new StackPanel { Margin = new Thickness(20), MaxWidth = 680 };
            panel.Children.Add(new TextBlock { Text = "OpenGrid XR Lights", FontSize = 24, Margin = new Thickness(0, 0, 0, 16) });
            var toggle = new CheckBox { Content = "Mirror my wheel lights in OpenGrid XR", IsChecked = enabled, Margin = new Thickness(0, 0, 0, 16) };
            panel.Children.Add(toggle);
            panel.Children.Add(new TextBlock { Text = "Connected wheel mirrors your existing hardware. Virtual wheel runs SimHub effects without hardware: select that mode, add its virtual device, then edit its LEDs in SimHub Devices. Each model has separate effects, button colors and brightness. Physical devices keep their own settings.", TextWrapping = TextWrapping.Wrap, Margin = new Thickness(0, 0, 0, 16) });
            foreach(var model in VirtualWheelModel.All)
            {
                var captured=model;
                var row=new StackPanel { Orientation=Orientation.Horizontal, Margin=new Thickness(0,0,0,10) };
                row.Children.Add(new TextBlock { Text=model.Name, Width=195, VerticalAlignment=VerticalAlignment.Center });
                var mode=new ComboBox { Width=155, SelectedIndex=settings.VirtualModels[model.Id-1]?1:0 };
                mode.Items.Add(model.Id==8 ? "Off" : "Connected wheel"); mode.Items.Add("Virtual wheel");
                mode.SelectedIndex=settings.VirtualModels[model.Id-1]?1:0;
                mode.SelectionChanged+=delegate {
                    lock(lifecycleGate) {
                        settings.VirtualModels[captured.Id-1]=mode.SelectedIndex==1;
                        ApplyVirtualModes(); Unbind();
                        System.Threading.Interlocked.Exchange(ref nextBind,0);
                    }
                    SaveSettings();
                };
                row.Children.Add(mode);
                var add=new Button { Content="Add virtual device", Margin=new Thickness(10,0,0,0), Padding=new Thickness(8,3,8,3) };
                add.Click+=async delegate {
                    add.IsEnabled=false;
                    try {
                        var devices=pluginManager.GetPlugin<DevicesPlugin>();
                        if(devices==null) throw new InvalidOperationException("Enable SimHub's Devices feature first.");
                        var existing=devices.GetDevices().FirstOrDefault(d=>d.DeviceDescriptor!=null && d.DeviceDescriptor.DeviceTypeID==captured.VirtualId);
                        if(existing!=null) { devices.DevicesPluginSettings.SelectedDeviceInstance=existing; status="Open Devices to edit "+existing.DeviceDescriptor.Name+" LEDs."; }
                        else {
                            var created=await devices.ShowAddDevice(add,captured.VirtualId,true,true);
                            if(created!=null) status="Added "+created.DeviceDescriptor.Name+". Open Devices to edit its LEDs.";
                        }
                        System.Threading.Interlocked.Exchange(ref nextBind,0);
                    } catch(Exception ex) {status="Cannot add virtual device: "+ex.Message;}
                    finally {add.IsEnabled=true;}
                };
                row.Children.Add(add); panel.Children.Add(row);
            }
            var labelPanel=new StackPanel { Margin=new Thickness(0,10,0,16) };
            var labelToggle=new CheckBox { Content="Sync Artemis encoder labels from GSI Companion", IsChecked=ultraLinkEnabled,
                Margin=new Thickness(0,0,0,8) };
            labelPanel.Children.Add(labelToggle);
            labelPanel.Children.Add(new TextBlock {
                Text="Select Artemis in GSI Companion and enable UltraLink. OpenGrid reads the three encoders' mode names and active modes automatically. It does not configure your wheel. Custom firmware ring colors are not captured by SimHub's host LED stream.",
                TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,0,0,12) });
            labelPanel.Children.Add(new TextBlock {
                Text="Optional values: paste the SimHub property for each mode, such as DataCorePlugin.GameData.NewData.BrakeBias. Leave blank to keep only the ring labels. Numbers show up to two decimals; missing values stay hidden.",
                TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,0,0,12) });
            var labelRows=new TextBlock[3,8];
            var encoderExpanders=new Expander[3];
            for(int i=0;i<3;i++)
            {
                var values=new StackPanel { Margin=new Thickness(0,6,0,10) };
                for(int j=0;j<8;j++)
                {
                    int encoder=i,mode=j;
                    var row=new Grid { Margin=new Thickness(0,0,0,6) };
                    row.ColumnDefinitions.Add(new ColumnDefinition { Width=new GridLength(135) });
                    row.ColumnDefinitions.Add(new ColumnDefinition { Width=new GridLength(1,GridUnitType.Star) });
                    var name=new TextBlock { Text="Mode "+(j+1),TextTrimming=TextTrimming.CharacterEllipsis,
                        VerticalAlignment=VerticalAlignment.Center,Margin=new Thickness(0,0,8,0) };
                    labelRows[i,j]=name;row.Children.Add(name);
                    var property=new TextBox { Text=settings.UltraLinkValueProperties[i][j],MaxLength=258,
                        MinWidth=220,Padding=new Thickness(5,3,5,3),
                        ToolTip="Optional SimHub property path for this mode. Paste the name from SimHub Available properties; this is not a formula." };
                    Grid.SetColumn(property,1);row.Children.Add(property);
                    property.LostKeyboardFocus+=delegate {
                        string normalized=UltraLinkPropertySource.NormalizeProperty(property.Text);
                        property.Text=normalized;
                        if(settings.UltraLinkValueProperties[encoder][mode]==normalized)return;
                        settings.UltraLinkValueProperties[encoder][mode]=normalized;SaveSettings();
                    };
                    values.Children.Add(row);
                }
                encoderExpanders[i]=new Expander { Header="Encoder "+(i+1)+(i==0?" · left":i==1?" · center":" · right"),Content=values,
                    Margin=new Thickness(0,0,0,6) };
                labelPanel.Children.Add(encoderExpanders[i]);
            }
            RoutedEventHandler labelChanged=delegate {
                ultraLinkEnabled=labelToggle.IsChecked==true;settings.UltraLinkLabelsEnabled=ultraLinkEnabled;SaveSettings();
            };
            labelToggle.Checked+=labelChanged;labelToggle.Unchecked+=labelChanged;
            var labelStatus=new TextBlock { TextWrapping=TextWrapping.Wrap,Margin=new Thickness(0,2,0,10) };
            labelPanel.Children.Add(labelStatus);
            var labelExpander=new Expander { Header="Artemis UltraLink labels and optional values",Content=labelPanel,Margin=new Thickness(0,8,0,16) };
            panel.Children.Add(labelExpander);
            var statusText = new TextBlock { Text = status, TextWrapping = TextWrapping.Wrap };
            panel.Children.Add(statusText);
            RoutedEventHandler changed = delegate
            {
                lock (lifecycleGate)
                {
                    enabled = toggle.IsChecked == true;
                    settings.Enabled = enabled;
                    ApplyVirtualModes();
                    System.Threading.Interlocked.Exchange(ref nextBind, 0);
                    if (!enabled) Unbind();
                    status = enabled ? "Waiting for supported wheels." : "Light mirroring is off.";
                }
                SaveSettings();
                statusText.Text = status;
            };
            toggle.Checked += changed;
            toggle.Unchecked += changed;
            var timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(500) };
            timer.Tick += delegate {
                statusText.Text=status;
                if(!labelExpander.IsExpanded)return;
                var labels=ultraLink;
                labelStatus.Text=!ultraLinkEnabled?"Encoder label sync is off.":labels!=null && labels.Available?
                    "GSI Companion mode properties available.":"Waiting for Artemis mode properties from GSI Companion.";
                for(int i=0;i<3;i++)if(encoderExpanders[i].IsExpanded)for(int j=0;j<8;j++)
                {
                    string name=null;
                    try{name=pluginManager.GetPropertyValue(UltraLinkPropertySource.Prefix+"Encoder"+(i+1)+".Mode"+(j+1)+"Name") as string;}catch(Exception){}
                    labelRows[i,j].Text=(j+1)+" · "+(string.IsNullOrWhiteSpace(name)?"Mode "+(j+1):name);
                    labelRows[i,j].ToolTip=name;
                }
            };
            var control = new UserControl { Content = panel };
            control.Loaded += delegate { timer.Start(); };
            control.Unloaded += delegate { timer.Stop(); };
            return control;
        }

        public void End(PluginManager pluginManager)
        {
            LocalUdpSender previous;
            lock (lifecycleGate)
            {
                stopped = true;
                ApplyVirtualModes();
                Unbind();
                forwarders = null;
                ultraLink=null;
                previous = sender;
                sender = null;
            }
            if (previous != null) previous.Dispose();
            if (settings != null)
            {
                try { this.SaveCommonSettings("GeneralSettings", settings); } catch (Exception) { }
            }
            status = "Stopped.";
        }
    }
}
