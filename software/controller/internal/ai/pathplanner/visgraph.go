package pathplanner

import (
	"math"

	"github.com/LiU-SeeGoals/controller/internal/info"
)

// Visibility-graph construction for the A* planner (see astar.go).
//
// Graph nodes are placed just outside every obstacle: a ring of points around
// each disc and one point outside each corner of each rectangle. Edges are
// checked lazily by A* with IsPathClear.

const (
	// visRingNodes is the number of graph nodes placed around each disc.
	visRingNodes = 8
	// visMargin is extra clearance (mm) between graph edges and obstacles.
	// It must be larger than PathClearanceMargin, or IsPathClear rejects the
	// edges between neighbouring ring nodes.
	visMargin = 40.0
)

// graphNodes returns all obstacle-hugging nodes (without start and goal),
// keeping only those inside the planning bounds and outside every obstacle.
func graphNodes(obstacles []Obstacle, cfg RRTConfig) []info.Position {
	var nodes []info.Position
	for _, obstacle := range obstacles {
		var candidates []info.Position
		if obstacle.rect {
			candidates = rectCornerNodes(obstacle)
		} else {
			candidates = ringNodes(obstacle)
		}

		for _, node := range candidates {
			// Clamping only changes a point that is off the field.
			if clampToPlanningBounds(node, cfg) != node {
				continue
			}
			if !isNodeValid(node, obstacles, false) {
				continue
			}
			nodes = append(nodes, node)
		}
	}
	return nodes
}

// ringNodes returns visRingNodes points on a circle around a disc obstacle,
// far enough out that edges between neighbouring points don't cut the disc.
func ringNodes(obstacle Obstacle) []info.Position {
	// The edge between two neighbours is closest to the centre at its middle,
	// at radius*cos(π/visRingNodes). Divide by that so the middle of each edge
	// is still Size+visMargin away.
	radius := (obstacle.Size + visMargin) / math.Cos(math.Pi/visRingNodes)

	nodes := make([]info.Position, 0, visRingNodes)
	for i := 0; i < visRingNodes; i++ {
		angle := 2 * math.Pi * float64(i) / visRingNodes
		nodes = append(nodes, info.Position{
			X: obstacle.Position.X + radius*math.Cos(angle),
			Y: obstacle.Position.Y + radius*math.Sin(angle),
		})
	}
	return nodes
}

// rectCornerNodes returns one point just outside each corner of a
// rectangular obstacle (using its expandedRect).
func rectCornerNodes(obstacle Obstacle) []info.Position {
	minX, maxX, minY, maxY := expandedRect(obstacle)
	minX, maxX = minX-visMargin, maxX+visMargin
	minY, maxY = minY-visMargin, maxY+visMargin

	return []info.Position{
		{X: minX, Y: minY},
		{X: maxX, Y: minY},
		{X: maxX, Y: maxY},
		{X: minX, Y: maxY},
	}
}
