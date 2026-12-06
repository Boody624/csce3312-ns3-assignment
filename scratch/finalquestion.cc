/*
 * CSCE 3312 - Part (d): ARP and IP fragmentation trace audit
 *
 *   Host A --- SwA --- R1 ==Core1== R2 ==Core2== R3 --- SwB --- Host B
 *
 *   LAN A 10.66.1.0/24  (R1 .1, Host A .2)   CSMA 100 Mbps, MTU 4000
 *   Core1 10.66.12.0/30 (R1 .1, R2 .2)       P2P 50 Mbps,  MTU 1400
 *   Core2 10.66.23.0/30 (R2 .1, R3 .2)       P2P 50 Mbps,  MTU 900
 *   LAN B 10.66.3.0/24  (R3 .1, Host B .2)   CSMA 100 Mbps, MTU 4000
 *
 *   UDP echo: client on Host A, server on Host B, 5 packets, 1 s interval.
 *
 * Run:  ./ns3 run "scratch/finalquestion --size=3000"
 *       ./ns3 run "scratch/finalquestion --size=600"
 *       ./ns3 run "scratch/finalquestion --size=3000 --arpQueue=10"   (extra: bigger ARP queue)
 */

#include "ns3/applications-module.h"
#include "ns3/bridge-module.h"
#include "ns3/core-module.h"
#include "ns3/csma-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"

#include <iomanip>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("FinalQuestion");

static void
AddRoute(Ptr<Node> node, const char* dst, const char* mask, const char* nextHop)
{
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    Ipv4StaticRoutingHelper h;
    Ptr<Ipv4StaticRouting> sr = h.GetStaticRouting(ipv4);
    Ipv4Address nh(nextHop);
    for (uint32_t i = 1; i < ipv4->GetNInterfaces(); ++i)
    {
        Ipv4InterfaceAddress a = ipv4->GetAddress(i, 0);
        if (a.GetMask().IsMatch(a.GetLocal(), nh))
        {
            if (std::string(dst) == "0.0.0.0")
            {
                sr->SetDefaultRoute(nh, i);
            }
            else
            {
                sr->AddNetworkRouteTo(Ipv4Address(dst), Ipv4Mask(mask), nh, i);
            }
            return;
        }
    }
    NS_FATAL_ERROR("No interface for next hop " << nextHop);
}

// Console evidence of fragmentation: every UDP IPv4 packet a node transmits is printed with
// its IP identification, fragment offset, MF flag and total length.
static void
IpTx(std::string who, Ptr<const Packet> p, Ptr<Ipv4> ipv4, uint32_t iface)
{
    Ipv4Header ip;
    p->PeekHeader(ip);
    if (ip.GetProtocol() != 17)
    {
        return;
    }
    std::cout << "  [IP Tx] t=" << std::fixed << std::setprecision(6)
              << Simulator::Now().GetSeconds() << " " << std::setw(6) << std::left << who
              << std::right << " if" << iface << " " << ip.GetSource() << " -> "
              << ip.GetDestination() << "  id=" << ip.GetIdentification()
              << "  offset=" << std::setw(4) << ip.GetFragmentOffset()
              << "  MF=" << (ip.IsLastFragment() ? 0 : 1) << "  len=" << std::setw(4)
              << ip.GetSerializedSize() + ip.GetPayloadSize() << std::endl;
    std::cout.unsetf(std::ios::fixed);
}

int
main(int argc, char* argv[])
{
    uint32_t size = 3000;
    uint32_t arpQueue = 3; // ns-3 default ArpCache::PendingQueueSize
    CommandLine cmd(__FILE__);
    cmd.AddValue("size", "UDP payload size (bytes)", size);
    cmd.AddValue("arpQueue", "Packets an ARP entry may queue while waiting for a reply", arpQueue);
    cmd.Parse(argc, argv);

    // While a router waits for an ARP reply it can only hold PendingQueueSize packets.
    // Fragments are separate packets, so a datagram split into more fragments than that
    // loses fragments on the very first transmission (see report).
    Config::SetDefault("ns3::ArpCache::PendingQueueSize", UintegerValue(arpQueue));

    std::string tag = "fq-" + std::to_string(size);
    if (arpQueue != 3)
    {
        tag += "-arpq" + std::to_string(arpQueue);
    }

    LogComponentEnable("UdpEchoClientApplication", LOG_LEVEL_INFO);
    LogComponentEnable("UdpEchoServerApplication", LOG_LEVEL_INFO);
    LogComponentEnableAll(LOG_PREFIX_TIME);

    std::cout << "ns-3 version: ns-3.43" << std::endl;
    std::cout << "ARP pending queue size = " << arpQueue << std::endl;
    std::cout << "UDP PacketSize = " << size << " bytes (IP datagram = " << size + 28
              << " bytes)" << std::endl;

    Ptr<Node> hostA = CreateObject<Node>();
    Ptr<Node> hostB = CreateObject<Node>();
    Ptr<Node> swA = CreateObject<Node>();
    Ptr<Node> swB = CreateObject<Node>();
    NodeContainer routers;
    routers.Create(3);
    Ptr<Node> r1 = routers.Get(0), r2 = routers.Get(1), r3 = routers.Get(2);

    // LANs: 100 Mbps, MTU 4000 on every CSMA device (hosts, routers and switch ports)
    CsmaHelper csma;
    csma.SetChannelAttribute("DataRate", DataRateValue(DataRate("100Mbps")));
    csma.SetDeviceAttribute("Mtu", UintegerValue(4000));
    auto buildLan = [&](Ptr<Node> host, Ptr<Node> router, Ptr<Node> sw) {
        NetDeviceContainer l1 = csma.Install(NodeContainer(host, sw));
        NetDeviceContainer l2 = csma.Install(NodeContainer(router, sw));
        BridgeHelper bridge;
        bridge.Install(sw, NetDeviceContainer(l1.Get(1), l2.Get(1)));
        return NetDeviceContainer(l1.Get(0), l2.Get(0)); // host, router
    };
    NetDeviceContainer lanA = buildLan(hostA, r1, swA);
    NetDeviceContainer lanB = buildLan(hostB, r3, swB);

    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", DataRateValue(DataRate("50Mbps")));
    p2p.SetDeviceAttribute("Mtu", UintegerValue(1400));
    NetDeviceContainer core1 = p2p.Install(r1, r2);
    p2p.SetDeviceAttribute("Mtu", UintegerValue(900));
    NetDeviceContainer core2 = p2p.Install(r2, r3);

    InternetStackHelper stack;
    stack.Install(NodeContainer(hostA, hostB));
    stack.Install(routers);

    Ipv4AddressHelper addr;
    addr.SetBase("10.66.1.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanA.Get(1))); // R1 10.66.1.1
    addr.Assign(NetDeviceContainer(lanA.Get(0))); // Host A 10.66.1.2
    addr.SetBase("10.66.12.0", "255.255.255.252");
    addr.Assign(core1); // R1 .1, R2 .2
    addr.SetBase("10.66.23.0", "255.255.255.252");
    addr.Assign(core2); // R2 .1, R3 .2
    addr.SetBase("10.66.3.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanB.Get(1))); // R3 10.66.3.1
    addr.Assign(NetDeviceContainer(lanB.Get(0))); // Host B 10.66.3.2

    // Manual static routes
    AddRoute(hostA, "0.0.0.0", "0.0.0.0", "10.66.1.1");                // Host A -> R1
    AddRoute(r1, "10.66.3.0", "255.255.255.0", "10.66.12.2");          // R1 -> LAN B via R2
    AddRoute(r2, "10.66.1.0", "255.255.255.0", "10.66.12.1");          // R2 -> LAN A via R1
    AddRoute(r2, "10.66.3.0", "255.255.255.0", "10.66.23.2");          // R2 -> LAN B via R3
    AddRoute(r3, "10.66.1.0", "255.255.255.0", "10.66.23.1");          // R3 -> LAN A via R2
    AddRoute(hostB, "0.0.0.0", "0.0.0.0", "10.66.3.1");                // Host B -> R3

    // Routing-table snapshot (console + file)
    Ipv4RoutingHelper::PrintRoutingTableAllAt(Seconds(1.5),
                                              Create<OutputStreamWrapper>(&std::cout));
    Ipv4RoutingHelper::PrintRoutingTableAllAt(
        Seconds(1.5),
        Create<OutputStreamWrapper>(tag + ".routes", std::ios::out));

    // Console fragmentation trace on both hosts and all three routers
    std::vector<std::pair<Ptr<Node>, std::string>> named = {
        {hostA, "HostA"}, {r1, "R1"}, {r2, "R2"}, {r3, "R3"}, {hostB, "HostB"}};
    for (auto& nn : named)
    {
        nn.first->GetObject<Ipv4L3Protocol>()->TraceConnectWithoutContext(
            "Tx",
            MakeBoundCallback(&IpTx, nn.second));
    }

    // Applications
    uint16_t port = 9;
    UdpEchoServerHelper server(port);
    ApplicationContainer sApp = server.Install(hostB);
    sApp.Start(Seconds(1.0));
    sApp.Stop(Seconds(12.0));

    UdpEchoClientHelper client(Ipv4Address("10.66.3.2"), port);
    client.SetAttribute("MaxPackets", UintegerValue(5));
    client.SetAttribute("Interval", TimeValue(Seconds(1.0)));
    client.SetAttribute("PacketSize", UintegerValue(size));
    ApplicationContainer cApp = client.Install(hostA);
    cApp.Start(Seconds(2.0));
    cApp.Stop(Seconds(12.0));

    // Traces: PCAP + ASCII on both LANs (host and router ports) and both core links
    csma.EnablePcap(tag + "-lanA", lanA, false);
    csma.EnablePcap(tag + "-lanB", lanB, false);
    p2p.EnablePcap(tag + "-core1", core1, false);
    p2p.EnablePcap(tag + "-core2", core2, false);
    AsciiTraceHelper ascii;
    Ptr<OutputStreamWrapper> as = ascii.CreateFileStream(tag + ".tr");
    csma.EnableAscii(as, lanA);
    csma.EnableAscii(as, lanB);
    p2p.EnableAscii(as, core1);
    p2p.EnableAscii(as, core2);

    Simulator::Stop(Seconds(12.0));
    Simulator::Run();
    Simulator::Destroy();
    std::cout << "\nTraces written: " << tag << "-*.pcap and " << tag << ".tr" << std::endl;
    return 0;
}
