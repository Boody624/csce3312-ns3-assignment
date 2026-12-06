/*
 * CSCE 3312 - Starting Point: Ping over a switched CSMA LAN
 *
 *   n0 (10.44.7.10) ---- Switch S ---- n1 (10.44.7.20)    subnet 10.44.7.0/24
 *   CSMA: 80 Mbps, 8 us.  The switch is a separate node running BridgeNetDevice.
 *
 * Run:  ./ns3 run "scratch/lan-ping --size=72 --stopTime=11"
 *       ./ns3 run "scratch/lan-ping --size=96 --stopTime=11"
 */

#include "ns3/applications-module.h"
#include "ns3/bridge-module.h"
#include "ns3/core-module.h"
#include "ns3/csma-module.h"
#include "ns3/internet-apps-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("LanPing");

int
main(int argc, char* argv[])
{
    double stopTime = 11.0;
    uint32_t size = 72;

    CommandLine cmd(__FILE__);
    cmd.AddValue("stopTime", "Simulation stop time in seconds", stopTime);
    cmd.AddValue("size", "ICMP Echo payload size in bytes", size);
    cmd.Parse(argc, argv);

    // Ping log component: prints every send/receive with timing details
    LogComponentEnable("Ping", LOG_LEVEL_INFO);
    LogComponentEnable("Ping", LOG_PREFIX_TIME);

    std::cout << "ns-3 version: ns-3.43" << std::endl;
    std::cout << "Payload size = " << size << " bytes, stop time = " << stopTime << " s"
              << std::endl;

    // Nodes: two hosts + one switch node
    NodeContainer hosts;
    hosts.Create(2);
    Ptr<Node> sw = CreateObject<Node>();

    CsmaHelper csma;
    csma.SetChannelAttribute("DataRate", DataRateValue(DataRate("80Mbps")));
    csma.SetChannelAttribute("Delay", TimeValue(MicroSeconds(8)));

    // Each host gets its own CSMA segment to the switch (one switch port each)
    NetDeviceContainer hostDevs;
    NetDeviceContainer switchPorts;
    for (uint32_t i = 0; i < hosts.GetN(); ++i)
    {
        NetDeviceContainer link = csma.Install(NodeContainer(hosts.Get(i), sw));
        hostDevs.Add(link.Get(0));
        switchPorts.Add(link.Get(1));
    }

    BridgeHelper bridge;
    bridge.Install(sw, switchPorts);

    InternetStackHelper stack;
    stack.Install(hosts); // switch is layer 2 only: no IP stack

    Ipv4AddressHelper addr;
    addr.SetBase("10.44.7.0", "255.255.255.0", "0.0.0.10"); // first address = .10
    Ipv4InterfaceContainer ifs = addr.Assign(hostDevs.Get(0));
    addr.SetBase("10.44.7.0", "255.255.255.0", "0.0.0.20"); // n1 = .20
    ifs.Add(addr.Assign(hostDevs.Get(1)));

    std::cout << "n0 = " << ifs.GetAddress(0) << ", n1 = " << ifs.GetAddress(1) << std::endl;

    // Modern PingHelper(remote, local) on n0 towards n1
    PingHelper ping(ifs.GetAddress(1), ifs.GetAddress(0));
    ping.SetAttribute("Interval", TimeValue(Seconds(0.8)));
    ping.SetAttribute("Size", UintegerValue(size));
    ping.SetAttribute("Count", UintegerValue(0)); // unlimited until stop
    ping.SetAttribute("VerboseMode", EnumValue(Ping::VERBOSE));
    ApplicationContainer apps = ping.Install(hosts.Get(0));
    apps.Start(Seconds(1.0));
    apps.Stop(Seconds(stopTime));

    csma.EnablePcap("lan-ping", hostDevs, false);

    Simulator::Stop(Seconds(stopTime));
    Simulator::Run();
    Simulator::Destroy();
    return 0;
}
