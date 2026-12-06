/*
 * CSCE 3312 - Part (c) companion program (standard C++ only, runs on Ideone).
 *
 * The real simulation is scratch/q4_ospf_failure.cc (ns-3.43), which needs the ns-3
 * library and therefore cannot compile on an online compiler. This companion runs the
 * same link-state shortest-path-first (Dijkstra) computation that ns-3's
 * Ipv4GlobalRouting performs, on the same topology and link costs, and prints the
 * route chosen from R1 to R7 before, during and after the R3-R5 failure.
 *
 * Topology (routers only; Host A hangs off R1, Host B off R7):
 *   Slow path R1-R2-R4-R7     : 20 Mbps, metric 9 per link
 *   Fast path R1-R3-R5-R6-R7  : 60 Mbps, metric 2 per link (8 in the variant run)
 *   R3-R5 fails at t = 18 s and is restored at t = 43 s.
 */

#include <climits>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <vector>

struct Link
{
    int a, b;
    int cost;
    bool up;
};

// Dijkstra from src; returns the path to dst and its total cost (INT_MAX if unreachable)
static std::pair<std::vector<int>, int>
ShortestPath(const std::vector<Link>& links, int nNodes, int src, int dst)
{
    std::vector<int> dist(nNodes + 1, INT_MAX), prev(nNodes + 1, -1);
    std::set<std::pair<int, int>> pq;
    dist[src] = 0;
    pq.insert({0, src});
    while (!pq.empty())
    {
        auto [d, u] = *pq.begin();
        pq.erase(pq.begin());
        for (const Link& l : links)
        {
            if (!l.up || (l.a != u && l.b != u))
            {
                continue;
            }
            int v = (l.a == u) ? l.b : l.a;
            if (d + l.cost < dist[v])
            {
                pq.erase({dist[v], v});
                dist[v] = d + l.cost;
                prev[v] = u;
                pq.insert({dist[v], v});
            }
        }
    }
    std::vector<int> path;
    if (dist[dst] == INT_MAX)
    {
        return {path, INT_MAX};
    }
    for (int v = dst; v != -1; v = prev[v])
    {
        path.insert(path.begin(), v);
    }
    return {path, dist[dst]};
}

static void
Report(const std::vector<Link>& links, const std::string& when)
{
    auto [path, cost] = ShortestPath(links, 7, 1, 7);
    std::cout << "  " << when << "\n    R1 -> R7 path: ";
    if (path.empty())
    {
        std::cout << "NO ROUTE\n";
        return;
    }
    for (size_t i = 0; i < path.size(); ++i)
    {
        std::cout << (i ? " -> " : "") << "R" << path[i];
    }
    bool fast = path.size() > 1 && path[1] == 3;
    std::cout << "   (cost " << cost << ", " << (fast ? "FAST path, 60 Mbps" : "SLOW path, 20 Mbps")
              << ")\n    R1 next hop toward Host B: R" << path[1] << "\n";
}

static void
Run(int fastMetric)
{
    const int slowMetric = 9;
    std::vector<Link> links = {{1, 2, slowMetric, true},
                               {2, 4, slowMetric, true},
                               {4, 7, slowMetric, true},
                               {1, 3, fastMetric, true},
                               {3, 5, fastMetric, true},
                               {5, 6, fastMetric, true},
                               {6, 7, fastMetric, true}};
    Link& r3r5 = links[4];

    std::cout << "=== Fast-path metric = " << fastMetric << " ===\n";
    std::cout << "  Slow path cost: 3 x " << slowMetric << " = " << 3 * slowMetric
              << "   Fast path cost: 4 x " << fastMetric << " = " << 4 * fastMetric << "\n";

    Report(links, "t = 14 s (before failure, all links up):");
    r3r5.up = false;
    Report(links, "t = 25 s (R3-R5 down, routes recomputed):");
    r3r5.up = true;
    Report(links, "t = 55 s (R3-R5 restored, routes recomputed):");
    std::cout << "\n";
}

int
main()
{
    std::cout << "CSCE 3312 Part (c) - SPF companion to scratch/q4_ospf_failure.cc (ns-3.43)\n\n";
    Run(2); // assignment baseline
    Run(8); // variant: every fast-path link metric = 8
    return 0;
}
