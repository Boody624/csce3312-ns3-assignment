# CSCE 3312 – Network Simulation Assignment (ns-3)

Source code for the CSCE 3312 (Computer Networks) ns-3 simulation assignment.
Built and run with **ns-3.43**.

| Part | File | Topic |
| --- | --- | --- |
| Starting point | `scratch/lan-ping.cc` | Ping over a switched CSMA LAN (PingHelper) |
| (a) | `scratch/q2c.cc` | Static routing, TCP file transfer, FlowMonitor |
| (b) | `scratch/part3_olsr.cc` | OLSR dynamic routing with two link failures |
| (c) | `scratch/q4_ospf_failure.cc` | OSPF-like (Ipv4GlobalRouting) routing with link failure |
| (c) companion | `scratch/q4_ospf_spf_companion.cc` | Standard C++ SPF route check that runs on Ideone |
| (d) | `scratch/finalquestion.cc` | ARP and IP fragmentation trace audit |

## Build

Copy the files into the `scratch/` folder of an ns-3.43 tree, then from the ns-3 root:

```
./ns3 configure --build-profile=default --enable-modules="core;network;internet;csma;bridge;point-to-point;applications;internet-apps;flow-monitor;olsr" --disable-examples --disable-tests
./ns3 build
```

## Run commands

```
./ns3 run "scratch/lan-ping --size=72 --stopTime=11"
./ns3 run "scratch/lan-ping --size=96 --stopTime=11"

./ns3 run "scratch/q2c --maxMiB=64"
./ns3 run "scratch/q2c --maxMiB=48"

./ns3 run "scratch/part3_olsr"
./ns3 run "scratch/part3_olsr --failTime1=24"

./ns3 run "scratch/q4_ospf_failure"
./ns3 run "scratch/q4_ospf_failure --fastMetric=8 --stopTime=200"
./ns3 run "scratch/q4_ospf_failure --bufKiB=1024"            # optional extra

./ns3 run "scratch/finalquestion --size=3000"
./ns3 run "scratch/finalquestion --size=600"
./ns3 run "scratch/finalquestion --size=3000 --arpQueue=10"  # optional extra
```

## Ideone links (part c)

- ns-3 source (needs the ns-3 library, so it does not compile on Ideone): https://ideone.com/VBeVWB
- Runnable SPF companion: https://ideone.com/9V3SvY

