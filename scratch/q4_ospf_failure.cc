/*
 * CSCE 3312 - Part (c): OSPF-like (Ipv4GlobalRouting / Dijkstra SPF) routing with link failure
 *
 *   Host A -- SwA -- R1
 *                   /  \
 *                 R2    R3
 *                 |      |
 *                 R4    R5
 *                 |      |
 *   Host B -- SwB -- R7 -- R6
 *
 *  Slow path R1-R2-R4-R7      : P2P 20 Mbps, 5 ms, metric 9 per link  (core cost 27)
 *  Fast path R1-R3-R5-R6-R7   : P2P 60 Mbps, 5 ms, metric 2 per link  (core cost  8)
 *  LANs: CSMA 100 Mbps.
 *  R3-R5 fails at 18 s and is restored at 43 s; global routes are recomputed after each event.
 *
 *  Note: standard ns-3 has no OSPF module. Ipv4GlobalRouting runs the same link-state
 *  shortest-path (Dijkstra) computation centrally, using per-interface metrics as link costs.
 *
 * Run:  ./ns3 run "scratch/q4_ospf_failure"
 *       ./ns3 run "scratch/q4_ospf_failure --fastMetric=8 --stopTime=200"
 *       ./ns3 run "scratch/q4_ospf_failure --bufKiB=1024"   (extra: 1 MiB buffers)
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

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("Q4OspfFailure");

static Ptr<PacketSink> g_sink;
static uint64_t g_lastRx = 0;
static uint64_t g_target = 0;
static double g_doneTime = -1;
static uint64_t g_slow = 0; // data packets R1->R2 in current interval
static uint64_t g_fast = 0; // data packets R1->R3 in current interval
static std::string g_prefix = "q4";

static void
CountData(uint64_t* c, Ptr<const Packet> p)
{
    if (p->GetSize() > 500)
    {
        (*c)++;
    }
}

static void
Progress()
{
    uint64_t rx = g_sink->GetTotalRx();
    std::cout << "[t=" << std::setw(5) << std::fixed << std::setprecision(1)
              << Simulator::Now().GetSeconds() << " s] BytesReceived = " << std::setw(10) << rx
              << " (" << std::setw(6) << std::setprecision(2) << rx / 1048576.0 << " MiB)"
              << "  last 2 s: " << std::setw(6) << (rx - g_lastRx) * 8.0 / 2.0 / 1e6 << " Mbps"
              << "  | data pkts slow(R1->R2): " << std::setw(5) << g_slow
              << "  fast(R1->R3): " << std::setw(5) << g_fast << std::endl;
    std::cout.unsetf(std::ios::fixed);
    std::cout << std::setprecision(6);
    g_lastRx = rx;
    g_slow = g_fast = 0;
    if (rx < g_target)
    {
        Simulator::Schedule(Seconds(2.0), &Progress);
    }
}

static void
ShowRoute(Ptr<Node> n, std::string label, Ipv4Address dst)
{
    Ipv4Header h;
    h.SetDestination(dst);
    Socket::SocketErrno err;
    Ptr<Ipv4Route> rt = n->GetObject<Ipv4>()->GetRoutingProtocol()->RouteOutput(nullptr, h, nullptr, err);
    std::cout << "    [route @ t=" << Simulator::Now().GetSeconds() << " s] " << label << " -> "
              << dst << " : " << (rt ? "next hop " : "NO ROUTE");
    if (rt)
    {
        std::cout << rt->GetGateway();
    }
    std::cout << std::endl;
}

static void
LinkEvent(Ptr<Node> a, uint32_t ifA, Ptr<Node> b, uint32_t ifB, bool up, std::string name)
{
    if (up)
    {
        a->GetObject<Ipv4>()->SetUp(ifA);
        b->GetObject<Ipv4>()->SetUp(ifB);
    }
    else
    {
        a->GetObject<Ipv4>()->SetDown(ifA);
        b->GetObject<Ipv4>()->SetDown(ifB);
    }
    std::cout << "*** t=" << Simulator::Now().GetSeconds() << " s: link " << name
              << (up ? " RESTORED (interfaces up)" : " FAILED (interfaces down)")
              << " -> Ipv4GlobalRoutingHelper::RecomputeRoutingTables() ***" << std::endl;
    Ipv4GlobalRoutingHelper::RecomputeRoutingTables();
}

int
main(int argc, char* argv[])
{
    uint32_t fastMetric = 2;
    uint32_t slowMetric = 9;
    double stopTime = 115.0;
    uint32_t maxMiB = 300;
    uint32_t bufKiB = 128; // TCP send/receive buffer (KiB); 128 = ns-3 default

    CommandLine cmd(__FILE__);
    cmd.AddValue("fastMetric", "Metric of each fast-path link", fastMetric);
    cmd.AddValue("stopTime", "Simulation stop time (s)", stopTime);
    cmd.AddValue("maxMiB", "MaxBytes in MiB", maxMiB);
    cmd.AddValue("prefix", "Output file prefix", g_prefix);
    cmd.AddValue("bufKiB", "TCP SndBuf/RcvBuf size in KiB (ns-3 default 128)", bufKiB);
    cmd.Parse(argc, argv);

    g_target = static_cast<uint64_t>(maxMiB) * 1048576;
    std::cout << "ns-3 version: ns-3.43" << std::endl;
    std::cout << "MaxBytes = " << maxMiB << " MiB, stop = " << stopTime << " s" << std::endl;
    std::cout << "Slow path R1-R2-R4-R7     : 3 links x " << slowMetric << " = "
              << 3 * slowMetric << std::endl;
    std::cout << "Fast path R1-R3-R5-R6-R7  : 4 links x " << fastMetric << " = "
              << 4 * fastMetric << std::endl;
    std::cout << "Expected preferred path   : "
              << (4 * fastMetric < 3 * slowMetric ? "FAST" : "SLOW") << std::endl;

    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(1448));
    // TCP buffers default to ns-3's 128 KiB. With 128 KiB the window, not the 60 Mbps link,
    // limits the fast path (~25 Mbps = 128 KiB / ~42 ms RTT). --bufKiB=1024 removes that limit.
    Config::SetDefault("ns3::TcpSocket::SndBufSize", UintegerValue(bufKiB * 1024));
    Config::SetDefault("ns3::TcpSocket::RcvBufSize", UintegerValue(bufKiB * 1024));
    std::cout << "TCP buffers = " << bufKiB << " KiB" << std::endl;

    Ptr<Node> hostA = CreateObject<Node>();
    Ptr<Node> hostB = CreateObject<Node>();
    Ptr<Node> swA = CreateObject<Node>();
    Ptr<Node> swB = CreateObject<Node>();
    NodeContainer routers;
    routers.Create(7);
    auto R = [&](int i) { return routers.Get(i - 1); };

    CsmaHelper csma;
    csma.SetChannelAttribute("DataRate", DataRateValue(DataRate("100Mbps")));
    auto buildLan = [&](Ptr<Node> host, Ptr<Node> router, Ptr<Node> sw) {
        NetDeviceContainer l1 = csma.Install(NodeContainer(host, sw));
        NetDeviceContainer l2 = csma.Install(NodeContainer(router, sw));
        BridgeHelper bridge;
        bridge.Install(sw, NetDeviceContainer(l1.Get(1), l2.Get(1)));
        return NetDeviceContainer(l1.Get(0), l2.Get(0));
    };
    NetDeviceContainer lanA = buildLan(hostA, R(1), swA);
    NetDeviceContainer lanB = buildLan(hostB, R(7), swB);

    PointToPointHelper slow;
    slow.SetDeviceAttribute("DataRate", DataRateValue(DataRate("20Mbps")));
    slow.SetChannelAttribute("Delay", TimeValue(MilliSeconds(5)));
    PointToPointHelper fast;
    fast.SetDeviceAttribute("DataRate", DataRateValue(DataRate("60Mbps")));
    fast.SetChannelAttribute("Delay", TimeValue(MilliSeconds(5)));

    struct Link
    {
        int a, b;
        const char* net;
        bool isFast;
        NetDeviceContainer d;
    };

    std::vector<Link> links = {{1, 2, "10.54.12.0", false},
                               {2, 4, "10.54.24.0", false},
                               {4, 7, "10.54.47.0", false},
                               {1, 3, "10.54.13.0", true},
                               {3, 5, "10.54.35.0", true},
                               {5, 6, "10.54.56.0", true},
                               {6, 7, "10.54.67.0", true}};
    for (auto& l : links)
    {
        l.d = (l.isFast ? fast : slow).Install(R(l.a), R(l.b));
    }

    InternetStackHelper stack; // list routing: static (prio 0) + global (prio -10)
    stack.Install(NodeContainer(hostA, hostB));
    stack.Install(routers);

    Ipv4AddressHelper addr;
    addr.SetBase("10.54.1.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanA.Get(1))); // R1 .1
    addr.Assign(NetDeviceContainer(lanA.Get(0))); // Host A .2
    addr.SetBase("10.54.7.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanB.Get(1))); // R7 .1
    addr.Assign(NetDeviceContainer(lanB.Get(0))); // Host B .2

    std::vector<std::pair<uint32_t, uint32_t>> ifIdx; // (ifA, ifB) per link
    for (auto& l : links)
    {
        addr.SetBase(l.net, "255.255.255.252");
        Ipv4InterfaceContainer ic = addr.Assign(l.d);
        uint32_t ia = ic.Get(0).second;
        uint32_t ib = ic.Get(1).second;
        uint16_t m = l.isFast ? fastMetric : slowMetric;
        R(l.a)->GetObject<Ipv4>()->SetMetric(ia, m); // per-interface OSPF-style cost
        R(l.b)->GetObject<Ipv4>()->SetMetric(ib, m);
        ifIdx.emplace_back(ia, ib);
    }

    // Host default routes (static)
    Ipv4StaticRoutingHelper srh;
    srh.GetStaticRouting(hostA->GetObject<Ipv4>())->SetDefaultRoute(Ipv4Address("10.54.1.1"), 1);
    srh.GetStaticRouting(hostB->GetObject<Ipv4>())->SetDefaultRoute(Ipv4Address("10.54.7.1"), 1);

    // OSPF-like link-state SPF for the routers
    Ipv4GlobalRoutingHelper::PopulateRoutingTables();

    // Failure / restore on R3-R5 (link index 4)
    const Link& f = links[4];
    Simulator::Schedule(Seconds(18.0), &LinkEvent, R(f.a), ifIdx[4].first, R(f.b),
                        ifIdx[4].second, false, std::string("R3<->R5"));
    Simulator::Schedule(Seconds(43.0), &LinkEvent, R(f.a), ifIdx[4].first, R(f.b),
                        ifIdx[4].second, true, std::string("R3<->R5"));

    // Routing tables to file + route lookups on console
    for (double t : {14.0, 25.0, 55.0})
    {
        std::ostringstream fn;
        fn << g_prefix << "-routes-t" << t << ".txt";
        Ptr<OutputStreamWrapper> s = Create<OutputStreamWrapper>(fn.str(), std::ios::out);
        Ipv4RoutingHelper::PrintRoutingTableAllAt(Seconds(t), s);
        Simulator::Schedule(Seconds(t), &ShowRoute, R(1), std::string("R1"), Ipv4Address("10.54.7.2"));
        Simulator::Schedule(Seconds(t), &ShowRoute, R(7), std::string("R7"), Ipv4Address("10.54.1.2"));
    }

    links[0].d.Get(0)->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&CountData, &g_slow));
    links[3].d.Get(0)->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&CountData, &g_fast));

    uint16_t port = 7000;
    PacketSinkHelper sinkH("ns3::TcpSocketFactory", InetSocketAddress(Ipv4Address::GetAny(), port));
    ApplicationContainer sinkApp = sinkH.Install(hostB);
    sinkApp.Start(Seconds(1.0));
    sinkApp.Stop(Seconds(stopTime));
    g_sink = DynamicCast<PacketSink>(sinkApp.Get(0));

    BulkSendHelper bulk("ns3::TcpSocketFactory", InetSocketAddress(Ipv4Address("10.54.7.2"), port));
    bulk.SetAttribute("MaxBytes", UintegerValue(g_target));
    bulk.SetAttribute("SendSize", UintegerValue(1448));
    ApplicationContainer src = bulk.Install(hostA);
    src.Start(Seconds(1.2));
    src.Stop(Seconds(stopTime));

    g_sink->TraceConnectWithoutContext(
        "Rx",
        MakeCallback(+[](Ptr<const Packet>, const Address&) {
            if (g_doneTime < 0 && g_sink->GetTotalRx() >= g_target)
            {
                g_doneTime = Simulator::Now().GetSeconds();
            }
        }));
    Simulator::Schedule(Seconds(2.0), &Progress);

    FlowMonitorHelper fmh;
    Ptr<FlowMonitor> monitor = fmh.InstallAll();

    Simulator::Stop(Seconds(stopTime));
    Simulator::Run();

    std::cout << "\n===== RESULTS (fast metric " << fastMetric << ") =====" << std::endl;
    std::cout << "final BytesReceived = " << g_sink->GetTotalRx() << " bytes ("
              << g_sink->GetTotalRx() / 1048576.0 << " MiB) -> "
              << (g_sink->GetTotalRx() == g_target ? "FULL FILE RECEIVED" : "INCOMPLETE")
              << std::endl;
    if (g_doneTime > 0)
    {
        std::cout << "Last byte received at t = " << g_doneTime << " s" << std::endl;
    }

    monitor->CheckForLostPackets();
    Ptr<Ipv4FlowClassifier> cls = DynamicCast<Ipv4FlowClassifier>(fmh.GetClassifier());
    std::cout << "\n----- FlowMonitor summary -----" << std::endl;
    double thrData = 0, delayData = 0, lossData = 0;
    for (auto& kv : monitor->GetFlowStats())
    {
        auto t = cls->FindFlow(kv.first);
        const auto& s = kv.second;
        double dur = (s.timeLastRxPacket - s.timeFirstTxPacket).GetSeconds();
        double thr = s.rxBytes * 8.0 / dur / 1e6;
        double dly = s.delaySum.GetSeconds() / s.rxPackets * 1000;
        double loss = 100.0 * (s.txPackets - s.rxPackets) / s.txPackets;
        bool data = (t.sourceAddress == Ipv4Address("10.54.1.2"));
        std::cout << "Flow " << kv.first << ": " << t.sourceAddress << ":" << t.sourcePort << " -> "
                  << t.destinationAddress << ":" << t.destinationPort
                  << (data ? "  [TCP data]" : "  [TCP ACKs]") << std::endl;
        std::cout << "  Tx packets/bytes : " << s.txPackets << " / " << s.txBytes << std::endl;
        std::cout << "  Rx packets/bytes : " << s.rxPackets << " / " << s.rxBytes << std::endl;
        std::cout << "  Lost packets     : " << s.txPackets - s.rxPackets << "  (" << loss
                  << " %)" << std::endl;
        std::cout << "  Avg delay        : " << dly << " ms" << std::endl;
        std::cout << "  Throughput       : " << thr << " Mbps" << std::endl;
        if (data)
        {
            thrData = thr;
            delayData = dly;
            lossData = loss;
        }
    }
    std::cout << "\n===== FINAL SUMMARY (data flow) =====" << std::endl;
    std::cout << "Throughput = " << thrData << " Mbps, Avg delay = " << delayData
              << " ms, Loss = " << lossData << " %" << std::endl;

    Simulator::Destroy();
    return 0;
}
