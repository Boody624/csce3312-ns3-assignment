/*
 * CSCE 3312 - Part (b): OLSR dynamic routing with two link failures
 *
 *   Host A -- SwA -- R1
 *                   /  \
 *                 R2    R3
 *                 |      |
 *   Host B -- SwB -- R4 -- R5
 *
 *  LANs: CSMA 100 Mbps / 8 us.  Core: P2P 20 Mbps / 5 ms.
 *  Path 1 (2 hops): R1-R2-R4   Path 2 (3 hops): R1-R3-R5-R4
 *  Failures (two-way 100 % packet drop):
 *     R2-R4 down at failTime1 (default 20 s), up at 32 s
 *     R1-R2 down at 50 s, up at 62 s
 *
 *  OLSR runs only on R1..R5. Hosts use a static default route.
 *  R1 and R4 advertise their LANs with OLSR HNA messages; no OLSR route is
 *  installed or recomputed by this program.
 *
 * Run:  ./ns3 run "scratch/part3_olsr"
 *       ./ns3 run "scratch/part3_olsr --failTime1=24"
 */

#include "ns3/applications-module.h"
#include "ns3/bridge-module.h"
#include "ns3/core-module.h"
#include "ns3/csma-module.h"
#include "ns3/flow-monitor-module.h"
#include "ns3/internet-module.h"
#include "ns3/network-module.h"
#include "ns3/olsr-module.h"
#include "ns3/point-to-point-module.h"

#include <iomanip>

using namespace ns3;

NS_LOG_COMPONENT_DEFINE("Part3Olsr");

static Ptr<PacketSink> g_sink;
static uint64_t g_lastRx = 0;
static uint64_t g_target = 0;
static double g_doneTime = -1;
static uint64_t g_dataViaR2 = 0; // data segments R1 -> R2 in current interval
static uint64_t g_dataViaR3 = 0; // data segments R1 -> R3 in current interval
static std::string g_prefix = "part3";

static void
CountData(uint64_t* ctr, Ptr<const Packet> p)
{
    if (p->GetSize() > 500) // TCP data segments (OLSR/ACK packets are small)
    {
        (*ctr)++;
    }
}

static void
Progress()
{
    uint64_t rx = g_sink->GetTotalRx();
    double mbps = (rx - g_lastRx) * 8.0 / 2.0 / 1e6;
    std::string note;
    if (rx == g_lastRx && rx < g_target)
    {
        note = "  <-- STALLED (no data delivered)";
    }
    std::cout << "[t=" << std::setw(5) << std::fixed << std::setprecision(1)
              << Simulator::Now().GetSeconds() << " s] BytesReceived = " << std::setw(10) << rx
              << " (" << std::setw(6) << std::setprecision(2) << rx / 1048576.0 << " MiB)"
              << "  last 2 s: " << std::setw(6) << std::setprecision(2) << mbps << " Mbps"
              << "  | data pkts R1->R2: " << std::setw(4) << g_dataViaR2
              << "  R1->R3: " << std::setw(4) << g_dataViaR3 << note << std::endl;
    std::cout.unsetf(std::ios::fixed);
    std::cout << std::setprecision(6);
    g_lastRx = rx;
    g_dataViaR2 = 0;
    g_dataViaR3 = 0;
    if (rx < g_target || Simulator::Now().GetSeconds() < 3)
    {
        Simulator::Schedule(Seconds(2.0), &Progress);
    }
    else
    {
        std::cout << "[progress] transfer finished, stopping progress printout" << std::endl;
    }
}

static void
SetLink(Ptr<RateErrorModel> em1, Ptr<RateErrorModel> em2, bool fail, std::string name)
{
    if (fail)
    {
        em1->Enable();
        em2->Enable();
    }
    else
    {
        em1->Disable();
        em2->Disable();
    }
    std::cout << "*** t=" << Simulator::Now().GetSeconds() << " s: link " << name
              << (fail ? " FAILED (both directions drop 100 %)" : " RESTORED") << " ***"
              << std::endl;
}

// Read-only lookup of the route R1 currently uses toward Host B (no route is installed)
static void
ShowRoute(Ptr<Node> node, std::string label, Ipv4Address dst)
{
    Ptr<Ipv4> ipv4 = node->GetObject<Ipv4>();
    Ipv4Header h;
    h.SetDestination(dst);
    Socket::SocketErrno err;
    Ptr<Ipv4Route> rt = ipv4->GetRoutingProtocol()->RouteOutput(nullptr, h, nullptr, err);
    std::cout << "    [route @ t=" << Simulator::Now().GetSeconds() << " s] " << label << " -> "
              << dst << " : ";
    if (rt)
    {
        std::cout << "next hop " << rt->GetGateway() << std::endl;
    }
    else
    {
        std::cout << "NO ROUTE" << std::endl;
    }
}

// Read-only monitor: every 0.1 s, look up the next hop R1 uses toward Host B and R4 uses
// toward Host A, and print a line whenever it changes. It never installs or changes a route.
static std::string
NextHop(Ptr<Node> node, Ipv4Address dst)
{
    Ipv4Header h;
    h.SetDestination(dst);
    Socket::SocketErrno err;
    Ptr<Ipv4Route> rt =
        node->GetObject<Ipv4>()->GetRoutingProtocol()->RouteOutput(nullptr, h, nullptr, err);
    if (!rt)
    {
        return "NO ROUTE";
    }
    std::ostringstream o;
    o << rt->GetGateway();
    return o.str();
}

static void
WatchRoutes(Ptr<Node> r1, Ptr<Node> r4, double stop)
{
    static std::string last1 = "-";
    static std::string last4 = "-";
    std::string n1 = NextHop(r1, Ipv4Address("10.33.4.2"));
    std::string n4 = NextHop(r4, Ipv4Address("10.33.1.2"));
    auto name = [](const std::string& nh) {
        if (nh == "10.33.12.2" || nh == "10.33.24.1") return std::string(" (via R2, path 1)");
        if (nh == "10.33.13.2" || nh == "10.33.45.2") return std::string(" (via R3/R5, path 2)");
        return std::string("");
    };
    if (n1 != last1)
    {
        std::cout << "    [route change] t=" << Simulator::Now().GetSeconds()
                  << " s: R1 -> Host B next hop " << n1 << name(n1) << std::endl;
        last1 = n1;
    }
    if (n4 != last4)
    {
        std::cout << "    [route change] t=" << Simulator::Now().GetSeconds()
                  << " s: R4 -> Host A next hop " << n4 << name(n4) << std::endl;
        last4 = n4;
    }
    if (Simulator::Now().GetSeconds() + 0.1 < stop)
    {
        Simulator::Schedule(Seconds(0.1), &WatchRoutes, r1, r4, stop);
    }
}

static void
Snapshot(NodeContainer routers, double t)
{
    std::ostringstream fn;
    fn << g_prefix << "-routes-t" << t << ".txt";
    Ptr<OutputStreamWrapper> s = Create<OutputStreamWrapper>(fn.str(), std::ios::out);
    for (uint32_t i = 0; i < routers.GetN(); ++i)
    {
        *s->GetStream() << "===== R" << i + 1 << " =====" << std::endl;
        routers.Get(i)->GetObject<Ipv4>()->GetRoutingProtocol()->PrintRoutingTable(s);
    }
    std::cout << "    [snapshot] routing tables at t=" << t << " s written to " << fn.str()
              << std::endl;
    ShowRoute(routers.Get(0), "R1", Ipv4Address("10.33.4.2"));
    ShowRoute(routers.Get(3), "R4", Ipv4Address("10.33.1.2"));
}

int
main(int argc, char* argv[])
{
    double failTime1 = 20.0;
    double restoreTime1 = 32.0;
    double failTime2 = 50.0;
    double restoreTime2 = 62.0;
    double stopTime = 140.0;
    uint32_t maxMiB = 180;

    CommandLine cmd(__FILE__);
    cmd.AddValue("failTime1", "Time R2-R4 fails (s)", failTime1);
    cmd.AddValue("stopTime", "Simulation stop time (s)", stopTime);
    cmd.AddValue("maxMiB", "MaxBytes in MiB", maxMiB);
    cmd.AddValue("prefix", "Output file prefix", g_prefix);
    cmd.Parse(argc, argv);

    g_target = static_cast<uint64_t>(maxMiB) * 1048576;
    std::cout << "ns-3 version: ns-3.43" << std::endl;
    std::cout << "MaxBytes = " << maxMiB << " MiB (" << g_target << " bytes)" << std::endl;
    std::cout << "Failures: R2-R4 " << failTime1 << "-" << restoreTime1 << " s, R1-R2 "
              << failTime2 << "-" << restoreTime2 << " s" << std::endl;

    Config::SetDefault("ns3::TcpSocket::SegmentSize", UintegerValue(1448));
    // OLSR needs ~11 s to learn routes (HELLO 2 s, TC/HNA 5 s), so the first SYN at 1.2 s
    // is dropped. ns-3's default SYN timeout is 3 s (doubling: 4.2, 10.2, 22.2, 46.2 s),
    // which would delay the connection until 46 s. Use the RFC 6298 initial RTO of 1 s
    // (as Linux does): retries at 2.2, 4.2, 8.2, 16.2 s -> connection opens at ~16.2 s.
    Config::SetDefault("ns3::TcpSocket::ConnTimeout", TimeValue(Seconds(1.0)));

    Ptr<Node> hostA = CreateObject<Node>();
    Ptr<Node> hostB = CreateObject<Node>();
    Ptr<Node> swA = CreateObject<Node>();
    Ptr<Node> swB = CreateObject<Node>();
    NodeContainer routers;
    routers.Create(5);
    auto R = [&](int i) { return routers.Get(i - 1); };

    // LANs
    CsmaHelper csma;
    csma.SetChannelAttribute("DataRate", DataRateValue(DataRate("100Mbps")));
    csma.SetChannelAttribute("Delay", TimeValue(MicroSeconds(8)));
    auto buildLan = [&](Ptr<Node> host, Ptr<Node> router, Ptr<Node> sw) {
        NetDeviceContainer l1 = csma.Install(NodeContainer(host, sw));
        NetDeviceContainer l2 = csma.Install(NodeContainer(router, sw));
        BridgeHelper bridge;
        bridge.Install(sw, NetDeviceContainer(l1.Get(1), l2.Get(1)));
        return NetDeviceContainer(l1.Get(0), l2.Get(0)); // host, router
    };
    NetDeviceContainer lanA = buildLan(hostA, R(1), swA);
    NetDeviceContainer lanB = buildLan(hostB, R(4), swB);

    // Core links
    PointToPointHelper p2p;
    p2p.SetDeviceAttribute("DataRate", DataRateValue(DataRate("20Mbps")));
    p2p.SetChannelAttribute("Delay", TimeValue(MilliSeconds(5)));
    NetDeviceContainer d12 = p2p.Install(R(1), R(2));
    NetDeviceContainer d24 = p2p.Install(R(2), R(4));
    NetDeviceContainer d13 = p2p.Install(R(1), R(3));
    NetDeviceContainer d35 = p2p.Install(R(3), R(5));
    NetDeviceContainer d45 = p2p.Install(R(4), R(5));

    // Internet stacks: OLSR on routers only
    OlsrHelper olsr;
    // OLSR runs on the core links only. The LAN interfaces (index 1 on R1 and R4, the first
    // device installed) are excluded, so no OLSR HELLOs go to the hosts; the LANs are
    // announced with HNA instead (below).
    olsr.ExcludeInterface(R(1), 1);
    olsr.ExcludeInterface(R(4), 1);
    Ipv4StaticRoutingHelper staticRh;
    Ipv4ListRoutingHelper list;
    list.Add(staticRh, 0);
    list.Add(olsr, 10);
    InternetStackHelper routerStack;
    routerStack.SetRoutingHelper(list);
    routerStack.Install(routers);

    InternetStackHelper hostStack; // static routing only
    hostStack.Install(NodeContainer(hostA, hostB));

    // Addresses
    Ipv4AddressHelper addr;
    addr.SetBase("10.33.1.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanA.Get(1))); // R1 .1
    addr.Assign(NetDeviceContainer(lanA.Get(0))); // Host A .2
    addr.SetBase("10.33.4.0", "255.255.255.0");
    addr.Assign(NetDeviceContainer(lanB.Get(1))); // R4 .1
    addr.Assign(NetDeviceContainer(lanB.Get(0))); // Host B .2
    addr.SetBase("10.33.12.0", "255.255.255.252");
    addr.Assign(d12);
    addr.SetBase("10.33.24.0", "255.255.255.252");
    addr.Assign(d24);
    addr.SetBase("10.33.13.0", "255.255.255.252");
    addr.Assign(d13);
    addr.SetBase("10.33.35.0", "255.255.255.252");
    addr.Assign(d35);
    addr.SetBase("10.33.45.0", "255.255.255.252");
    addr.Assign(d45);

    // Host default routes
    staticRh.GetStaticRouting(hostA->GetObject<Ipv4>())
        ->SetDefaultRoute(Ipv4Address("10.33.1.1"), 1);
    staticRh.GetStaticRouting(hostB->GetObject<Ipv4>())
        ->SetDefaultRoute(Ipv4Address("10.33.4.1"), 1);

    // HNA: R1 and R4 announce their attached LAN prefixes inside OLSR
    auto getOlsr = [](Ptr<Node> n) {
        Ptr<Ipv4ListRouting> lr = DynamicCast<Ipv4ListRouting>(n->GetObject<Ipv4>()->GetRoutingProtocol());
        int16_t prio;
        for (uint32_t i = 0; i < lr->GetNRoutingProtocols(); ++i)
        {
            Ptr<olsr::RoutingProtocol> o =
                DynamicCast<olsr::RoutingProtocol>(lr->GetRoutingProtocol(i, prio));
            if (o)
            {
                return o;
            }
        }
        return Ptr<olsr::RoutingProtocol>();
    };
    getOlsr(R(1))->AddHostNetworkAssociation(Ipv4Address("10.33.1.0"), Ipv4Mask("255.255.255.0"));
    getOlsr(R(4))->AddHostNetworkAssociation(Ipv4Address("10.33.4.0"), Ipv4Mask("255.255.255.0"));

    // Two-way packet-drop failure model on R2-R4 and R1-R2
    auto makeEm = [](Ptr<NetDevice> d) {
        Ptr<RateErrorModel> em = CreateObject<RateErrorModel>();
        em->SetAttribute("ErrorRate", DoubleValue(1.0));
        em->SetAttribute("ErrorUnit", StringValue("ERROR_UNIT_PACKET"));
        em->Disable();
        d->SetAttribute("ReceiveErrorModel", PointerValue(em));
        return em;
    };
    Ptr<RateErrorModel> em24a = makeEm(d24.Get(0)), em24b = makeEm(d24.Get(1));
    Ptr<RateErrorModel> em12a = makeEm(d12.Get(0)), em12b = makeEm(d12.Get(1));
    Simulator::Schedule(Seconds(failTime1), &SetLink, em24a, em24b, true, "R2<->R4");
    Simulator::Schedule(Seconds(restoreTime1), &SetLink, em24a, em24b, false, "R2<->R4");
    Simulator::Schedule(Seconds(failTime2), &SetLink, em12a, em12b, true, "R1<->R2");
    Simulator::Schedule(Seconds(restoreTime2), &SetLink, em12a, em12b, false, "R1<->R2");

    // Path counters on R1's two core interfaces
    d12.Get(0)->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&CountData, &g_dataViaR2));
    d13.Get(0)->TraceConnectWithoutContext("MacTx", MakeBoundCallback(&CountData, &g_dataViaR3));

    // Routing-table snapshots
    for (double t : {16.0, 28.0, 40.0, 58.0, 74.0})
    {
        Simulator::Schedule(Seconds(t), &Snapshot, routers, t);
    }

    // Applications
    uint16_t port = 6000;
    PacketSinkHelper sinkH("ns3::TcpSocketFactory", InetSocketAddress(Ipv4Address::GetAny(), port));
    ApplicationContainer sinkApp = sinkH.Install(hostB);
    sinkApp.Start(Seconds(1.0));
    sinkApp.Stop(Seconds(stopTime));
    g_sink = DynamicCast<PacketSink>(sinkApp.Get(0));

    BulkSendHelper bulk("ns3::TcpSocketFactory",
                        InetSocketAddress(Ipv4Address("10.33.4.2"), port));
    bulk.SetAttribute("MaxBytes", UintegerValue(g_target));
    bulk.SetAttribute("SendSize", UintegerValue(1448));
    ApplicationContainer src = bulk.Install(hostA);
    src.Start(Seconds(1.2));
    src.Stop(Seconds(stopTime));

    g_sink->TraceConnectWithoutContext(
        "Rx",
        MakeCallback(+[](Ptr<const Packet>, const Address&) {
            static double lastRxTime = -1;
            double now = Simulator::Now().GetSeconds();
            if (lastRxTime > 0 && now - lastRxTime > 1.0)
            {
                std::cout << "    [gap] no TCP data reached Host B from t=" << lastRxTime
                          << " s to t=" << now << " s (" << now - lastRxTime
                          << " s outage); delivery resumed" << std::endl;
            }
            lastRxTime = now;
            if (g_doneTime < 0 && g_sink->GetTotalRx() >= g_target)
            {
                g_doneTime = Simulator::Now().GetSeconds();
            }
        }));
    Simulator::Schedule(Seconds(2.0), &Progress);
    Simulator::Schedule(Seconds(0.1), &WatchRoutes, R(1), R(4), stopTime);

    FlowMonitorHelper fmh;
    Ptr<FlowMonitor> monitor = fmh.InstallAll();

    Simulator::Stop(Seconds(stopTime));
    Simulator::Run();

    std::cout << "\n===== RESULTS =====" << std::endl;
    std::cout << "BytesReceived = " << g_sink->GetTotalRx() << " bytes ("
              << g_sink->GetTotalRx() / 1048576.0 << " MiB) -> "
              << (g_sink->GetTotalRx() == g_target ? "FULL FILE RECEIVED" : "INCOMPLETE")
              << std::endl;
    if (g_doneTime > 0)
    {
        std::cout << "Last byte received at t = " << g_doneTime << " s, average goodput "
                  << g_target * 8.0 / (g_doneTime - 1.2) / 1e6 << " Mbps" << std::endl;
    }

    monitor->CheckForLostPackets();
    Ptr<Ipv4FlowClassifier> cls = DynamicCast<Ipv4FlowClassifier>(fmh.GetClassifier());
    std::cout << "\n----- FlowMonitor summary (TCP flows; OLSR control packets are broadcast and not\n"
                 "      classified as flows) -----"
              << std::endl;
    uint32_t olsrFlows = 0;
    for (auto& kv : monitor->GetFlowStats())
    {
        auto t = cls->FindFlow(kv.first);
        if (t.protocol != 6)
        {
            olsrFlows++; // OLSR control (UDP 698)
            continue;
        }
        const auto& s = kv.second;
        double dur = (s.timeLastRxPacket - s.timeFirstTxPacket).GetSeconds();
        std::cout << "Flow " << kv.first << ": " << t.sourceAddress << ":" << t.sourcePort << " -> "
                  << t.destinationAddress << ":" << t.destinationPort << std::endl;
        std::cout << "  Tx packets/bytes : " << s.txPackets << " / " << s.txBytes << std::endl;
        std::cout << "  Rx packets/bytes : " << s.rxPackets << " / " << s.rxBytes << std::endl;
        std::cout << "  Lost packets     : " << s.lostPackets << " (Tx-Rx = "
                  << s.txPackets - s.rxPackets << ")" << std::endl;
        std::cout << "  Avg delay        : " << s.delaySum.GetSeconds() / s.rxPackets * 1000
                  << " ms" << std::endl;
        std::cout << "  Throughput       : " << s.rxBytes * 8.0 / dur / 1e6 << " Mbps" << std::endl;
    }

    Simulator::Destroy();
    return 0;
}
