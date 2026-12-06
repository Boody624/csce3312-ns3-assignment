/*
 * CSCE 3312 - Part (a): Static routing and TCP file transfer
 *
 *  Host A -- SwA -- R1      LAN B: R6 -- SwB -- Host B
 *  Core links: R1-R2, R1-R3, R2-R3, R2-R4, R3-R5, R4-R5, R4-R6, R5-R6
 *  LANs: CSMA 80 Mbps / 8 us.  Core: P2P 30 Mbps / 4 ms.
 *  Forward path: A -> R1 -> R3 -> R5 -> R6 -> B
 *  Return path : B -> R6 -> R4 -> R2 -> R1 -> A
 *
 * Run:  ./ns3 run "scratch/q2c --maxMiB=64"
 *       ./ns3 run "scratch/q2c --maxMiB=48"
 */

#include "ns3/applications-module.h"
#include "ns3/bridge-module.h"
#include "ns3/core-module.h"
#include "ns3/csma-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/point-to-point-module.h"

#include <iomanip>
#include <map>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("Q2cStaticRouting");

// ---------- helpers ----------

// Counts data packets (payload > 0) and pure ACKs transmitted on each P2P direction
struct LinkCounter
{
    std::string name;
    uint64_t data = 0;
    uint64_t acks = 0;
};

static std::map<std::string, LinkCounter> g_counters;

static void
P2pTx(std::string key, Ptr<const Packet> p)
{
    Ptr<Packet> c = p->Copy();
    PppHeader ppp;
    c->RemoveHeader(ppp);
    Ipv4Header ip;
    c->RemoveHeader(ip);
    if (ip.GetProtocol() != 6)
    {
        return;
    }
    TcpHeader tcp;
    c->RemoveHeader(tcp);
    if (c->GetSize() > 0)
    {
        g_counters[key].data++;
    }
    else
    {
        g_counters[key].acks++;
    }
}

// Add "dst/mask via nextHop" on node, automatically picking the interface whose
// subnet contains nextHop.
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

int
main(int argc, char* argv[])
{
    uint32_t maxMiB = 64;
    double stopTime = 45.0;
    CommandLine cmd(__FILE__);
    cmd.AddValue("maxMiB", "BulkSend MaxBytes in MiB", maxMiB);
    cmd.AddValue("stopTime", "Simulation stop time (s)", stopTime);
    cmd.Parse(argc, argv);

    const uint64_t maxBytes = static_cast<uint64_t>(maxMiB) * 1024 * 1024;
    std::cout << "ns-3 version: ns-3.43" << std::endl;
    std::cout << "MaxBytes = " << maxMiB << " MiB (" << maxBytes << " bytes), SendSize = 1448"
              << std::endl;

    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(1448));

    // ---------- nodes ----------
    Ptr<Node> hostA = CreateObject<Node>();
    Ptr<Node> hostB = CreateObject<Node>();
    Ptr<Node> swA = CreateObject<Node>();
    Ptr<Node> swB = CreateObject<Node>();
    NodeContainer R;
    R.Create(6);
    Ptr<Node> r[7]; // r[1]..r[6] = R1..R6
    NodeContainer routers;
    for (int i = 1; i <= 6; ++i)
    {
        r[i] = R.Get(i - 1);
        routers.Add(r[i]);
    }

    // ---------- LANs (CSMA + bridge switch) ----------
    CsmaHelper csma;
    csma.SetChannelAttribute("DataRate", DataRateValue(DataRate("80Mbps")));
    csma.SetChannelAttribute("Delay", TimeValue(MicroSeconds(8)));

    auto buildLan = [&](Ptr<Node> host, Ptr<Node> router, Ptr<Node> sw) {
        NetDeviceContainer ports;
        NetDeviceContainer l1 = csma.Install(NodeContainer(host, sw));
        NetDeviceContainer l2 = csma.Install(NodeContainer(router, sw));
        ports.Add(l1.Get(1));
        ports.Add(l2.Get(1));
        BridgeHelper bridge;
        bridge.Install(sw, ports);
        NetDeviceContainer endDevs;
        endDevs.Add(l1.Get(0)); // host
        endDevs.Add(l2.Get(0)); // router
        return endDevs;
    };
    NetDeviceContainer lanA = buildLan(hostA, r[1], swA);
    NetDeviceContainer lanB = buildLan(hostB, r[6], swB);

    // ---------- core links ----------
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", DataRateValue(DataRate("30Mbps")));
    p2p.SetChannelAttribute("Delay", TimeValue(MilliSeconds(4)));

    struct Link
    {
        int a, b;
        const char* net;
        NetDeviceContainer devs;
    };

    std::vector<Link> links = {{1, 2, "10.22.12.0"},
                               {1, 3, "10.22.13.0"},
                               {2, 3, "10.22.23.0"},
                               {2, 4, "10.22.24.0"},
                               {3, 5, "10.22.35.0"},
                               {4, 5, "10.22.45.0"},
                               {4, 6, "10.22.46.0"},
                               {5, 6, "10.22.56.0"}};
    for (auto& l : links)
    {
        l.devs = p2p.Install(r[l.a], r[l.b]); // devs.Get(0) = lower-numbered router
    }

    // ---------- IP ----------
    InternetStackHelper stack;
    stack.Install(NodeContainer(hostA, hostB));
    stack.Install(routers);

    Ipv4AddressHelper addr;
    addr.SetBase("10.22.1.0", "255.255.255.0");
    // R1 = .1, Host A = .2
    addr.Assign(NetDeviceContainer(lanA.Get(1))); // R1 -> .1
    addr.Assign(NetDeviceContainer(lanA.Get(0))); // Host A -> .2
    addr.SetBase("10.22.6.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanB.Get(1))); // R6 -> .1
    addr.Assign(NetDeviceContainer(lanB.Get(0))); // Host B -> .2
    for (auto& l : links)
    {
        addr.SetBase(l.net, "255.255.255.252");
        addr.Assign(l.devs); // lower-numbered router .1, other .2
    }

    // ---------- static routes ----------
    const char* LANA = "10.22.1.0";
    const char* LANB = "10.22.6.0";
    const char* M24 = "255.255.255.0";
    AddRoute(hostA, "0.0.0.0", "0.0.0.0", "10.22.1.1"); // Host A default -> R1
    AddRoute(r[1], LANB, M24, "10.22.13.2");             // R1 -> LAN B via R3
    AddRoute(r[2], LANA, M24, "10.22.12.1");             // R2 -> LAN A via R1
    AddRoute(r[2], LANB, M24, "10.22.24.2");             // R2 -> LAN B via R4
    AddRoute(r[3], LANA, M24, "10.22.13.1");             // R3 -> LAN A via R1
    AddRoute(r[3], LANB, M24, "10.22.35.2");             // R3 -> LAN B via R5
    AddRoute(r[4], LANA, M24, "10.22.24.1");             // R4 -> LAN A via R2
    AddRoute(r[4], LANB, M24, "10.22.46.2");             // R4 -> LAN B via R6
    AddRoute(r[5], LANA, M24, "10.22.35.1");             // R5 -> LAN A via R3
    AddRoute(r[5], LANB, M24, "10.22.56.2");             // R5 -> LAN B via R6
    AddRoute(r[6], LANA, M24, "10.22.46.1");             // R6 -> LAN A via R4
    AddRoute(hostB, "0.0.0.0", "0.0.0.0", "10.22.6.1"); // Host B default -> R6

    // Print routing tables (file) for evidence
    Ptr<OutputStreamWrapper> rt = Create<OutputStreamWrapper>("q2c.routes", std::ios::out);
    Ipv4RoutingHelper::PrintRoutingTableAllAt(Seconds(1.0), rt);

    // ---------- per-link packet counters (forward/return path evidence) ----------
    for (auto& l : links)
    {
        std::string ab = "R" + std::to_string(l.a) + "->R" + std::to_string(l.b);
        std::string ba = "R" + std::to_string(l.b) + "->R" + std::to_string(l.a);
        g_counters[ab].name = ab;
        g_counters[ba].name = ba;
        l.devs.Get(0)->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&P2pTx, ab));
        l.devs.Get(1)->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&P2pTx, ba));
    }

    // ---------- applications ----------
    Ipv4Address hostBAddr("10.22.6.2");
    uint16_t port = 5000;
    PacketSinkHelper sinkH("ns3::TcpSocketFactory", InetSocketAddress(Ipv4Address::GetAny(), port));
    ApplicationContainer sinkApp = sinkH.Install(hostB);
    sinkApp.Start(Seconds(1.0));
    sinkApp.Stop(Seconds(stopTime));

    BulkSendHelper bulk("ns3::TcpSocketFactory", InetSocketAddress(hostBAddr, port));
    bulk.SetAttribute("MaxBytes", UintegerValue(maxBytes));
    bulk.SetAttribute("SendSize", UintegerValue(1448));
    ApplicationContainer srcApp = bulk.Install(hostA);
    srcApp.Start(Seconds(1.2));
    srcApp.Stop(Seconds(stopTime));

    // Record when the last byte arrives
    Ptr<PacketSink> sink = DynamicCast<PacketSink>(sinkApp.Get(0));
    static double s_doneTime = -1;
    sink->TraceConnectWithoutContext(
        "Rx",
        MakeBoundCallback(
            +[](Ptr<PacketSink> s, uint64_t target, Ptr<const Packet>, const Address&) {
                if (s_doneTime < 0 && s->GetTotalRx() >= target)
                {
                    s_doneTime = Simulator::Now().GetSeconds();
                }
            },
            sink,
            maxBytes));

    FlowMonitorHelper fmh;
    Ptr<FlowMonitor> monitor = fmh.InstallAll();

    p2p.EnablePcap("q2c-core", links[1].devs.Get(0), false); // R1->R3 (forward data)
    p2p.EnablePcap("q2c-core", links[3].devs.Get(1), false); // R4 side of R2-R4 (ACKs)

    Simulator::Stop(Seconds(stopTime));
    Simulator::Run();

    // ---------- results ----------
    std::cout << "\n===== RESULTS (MaxBytes = " << maxMiB << " MiB) =====" << std::endl;
    std::cout << "BytesReceived = " << sink->GetTotalRx() << " bytes ("
              << sink->GetTotalRx() / 1048576.0 << " MiB)" << std::endl;
    std::cout << "Expected      = " << maxBytes << " bytes -> "
              << (sink->GetTotalRx() == maxBytes ? "TRANSFER COMPLETE" : "INCOMPLETE") << std::endl;
    if (s_doneTime > 0)
    {
        std::cout << "Last byte received at t = " << s_doneTime << " s (transfer time "
                  << s_doneTime - 1.2 << " s, goodput "
                  << maxBytes * 8.0 / (s_doneTime - 1.2) / 1e6 << " Mbps)" << std::endl;
    }

    monitor->CheckForLostPackets();
    Ptr<Ipv4FlowClassifier> cls = DynamicCast<Ipv4FlowClassifier>(fmh.GetClassifier());
    std::cout << "\n----- FlowMonitor summary -----" << std::endl;
    for (auto& kv : monitor->GetFlowStats())
    {
        auto t = cls->FindFlow(kv.first);
        const FlowMonitor::FlowStats& s = kv.second;
        double dur = (s.timeLastRxPacket - s.timeFirstTxPacket).GetSeconds();
        std::cout << "Flow " << kv.first << ": " << t.sourceAddress << ":" << t.sourcePort << " -> "
                  << t.destinationAddress << ":" << t.destinationPort
                  << (t.sourceAddress == Ipv4Address("10.22.1.2") ? "  [TCP data A->B]"
                                                                   : "  [TCP ACKs B->A]")
                  << std::endl;
        std::cout << "  Tx packets/bytes : " << s.txPackets << " / " << s.txBytes << std::endl;
        std::cout << "  Rx packets/bytes : " << s.rxPackets << " / " << s.rxBytes << std::endl;
        std::cout << "  Lost packets     : " << s.lostPackets << "  (loss "
                  << std::fixed << std::setprecision(4)
                  << (s.txPackets ? 100.0 * (s.txPackets - s.rxPackets) / s.txPackets : 0)
                  << " %)" << std::endl;
        std::cout << "  Avg delay        : "
                  << (s.rxPackets ? s.delaySum.GetSeconds() / s.rxPackets * 1000 : 0) << " ms"
                  << std::endl;
        std::cout << "  Throughput       : " << (dur > 0 ? s.rxBytes * 8.0 / dur / 1e6 : 0)
                  << " Mbps" << std::endl;
        std::cout.unsetf(std::ios::fixed);
        std::cout << std::setprecision(6);
    }

    std::cout << "\n----- Per-link TCP packet counts (path evidence) -----" << std::endl;
    std::cout << std::left << std::setw(10) << "Link" << std::setw(14) << "DataSegs"
              << "PureACKs" << std::endl;
    for (auto& kv : g_counters)
    {
        std::cout << std::left << std::setw(10) << kv.first << std::setw(14) << kv.second.data
                  << kv.second.acks << std::endl;
    }
    std::cout << "(Routing tables written to q2c.routes)" << std::endl;

    Simulator::Destroy();
    return 0;
}
