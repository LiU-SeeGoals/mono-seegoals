package pathplanner

import (
	"container/heap"
	"math"

	"github.com/LiU-SeeGoals/controller/internal/info"
)

// A* search over the visibility graph built in visgraph.go.

// runAStar returns the shortest collision-free path from start to goal through
// the visibility graph, starting with start and ending with goal. It returns
// nil if no path exists.
func runAStar(start, goal info.Position, obstacles []Obstacle, cfg RRTConfig) []info.Position {
	// Direct shot: same check as connectToGoalIfClear in planner.go.
	if isNodeValid(goal, obstacles, false) && IsPathClear(start, goal, obstacles, PathClearanceMargin) {
		return []info.Position{start, goal}
	}

	// Graph: start is node 0, goal is node 1, then every obstacle-hugging node.
	const startIdx, goalIdx = 0, 1
	nodes := append([]info.Position{start, goal}, graphNodes(obstacles, cfg)...)

	g := make([]float64, len(nodes))   // best distance found from start to each node
	parent := make([]int, len(nodes))  // node we came from on that best route
	closed := make([]bool, len(nodes)) // true once a node's g is final
	for i := range nodes {
		g[i] = math.Inf(1)
		parent[i] = -1
	}
	g[startIdx] = 0

	open := &astarQueue{}
	heap.Push(open, astarItem{node: startIdx, f: distanceBetween(start, goal)})

	for open.Len() > 0 {
		cur := heap.Pop(open).(astarItem).node
		if closed[cur] {
			continue // an older, worse copy of a node we already finished
		}
		if cur == goalIdx {
			return reconstructPath(nodes, parent, goalIdx)
		}
		closed[cur] = true

		for n := range nodes {
			if closed[n] {
				continue
			}
			newG := g[cur] + distanceBetween(nodes[cur], nodes[n])
			if newG >= g[n] {
				continue // not shorter than what we already have
			}
			if !IsPathClear(nodes[cur], nodes[n], obstacles, PathClearanceMargin) {
				continue
			}
			g[n] = newG
			parent[n] = cur
			heap.Push(open, astarItem{node: n, f: newG + distanceBetween(nodes[n], goal)})
		}
	}
	return nil // queue empty: the goal can't be reached
}

// reconstructPath follows parent indices back from the goal node and returns
// the path in start→goal order. The start node has parent -1.
func reconstructPath(nodes []info.Position, parent []int, goalIdx int) []info.Position {
	var path []info.Position
	for i := goalIdx; i != -1; i = parent[i] {
		path = append(path, nodes[i])
	}

	// We walked goal→start, so reverse it.
	for a, b := 0, len(path)-1; a < b; a, b = a+1, b-1 {
		path[a], path[b] = path[b], path[a]
	}
	return path
}

// astarItem is one entry in the open set: a node index and its f = g + h score.
type astarItem struct {
	node int
	f    float64
}

// astarQueue is a min-priority queue of astarItems for container/heap.
type astarQueue []astarItem

func (q astarQueue) Len() int { return len(q) }

// Less orders by f; ties are broken by node index so results are deterministic.
func (q astarQueue) Less(i, j int) bool {
	if q[i].f != q[j].f {
		return q[i].f < q[j].f
	}
	return q[i].node < q[j].node
}

func (q astarQueue) Swap(i, j int) { q[i], q[j] = q[j], q[i] }

func (q *astarQueue) Push(x any) { *q = append(*q, x.(astarItem)) }

func (q *astarQueue) Pop() any {
	old := *q
	item := old[len(old)-1]
	*q = old[:len(old)-1]
	return item
}
