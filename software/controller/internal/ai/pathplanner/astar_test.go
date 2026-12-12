package pathplanner

import (
	"slices"
	"testing"

	"github.com/LiU-SeeGoals/controller/internal/info"
)

// robotAt returns a robot obstacle centred on (x, y).
func robotAt(x, y float64) Obstacle {
	return Obstacle{Position: info.Position{X: x, Y: y}, Size: RobotSafetyRadius}
}

// wallOfRobots returns three robots in a vertical line at x = 1000. The gaps
// between them are too narrow to drive through, so paths must go around.
func wallOfRobots() []Obstacle {
	return []Obstacle{robotAt(1000, -600), robotAt(1000, 0), robotAt(1000, 600)}
}

// checkPath fails the test unless path goes from start to goal and every
// segment passes IsPathClear.
func checkPath(t *testing.T, path []info.Position, start, goal info.Position, obstacles []Obstacle) {
	t.Helper()
	if len(path) < 2 {
		t.Fatalf("expected a path, got %v", path)
	}
	if path[0] != start || path[len(path)-1] != goal {
		t.Fatalf("path must go from %v to %v, got %v", start, goal, path)
	}
	for i := 1; i < len(path); i++ {
		if !IsPathClear(path[i-1], path[i], obstacles, PathClearanceMargin) {
			t.Fatalf("segment %d (%v → %v) is blocked", i, path[i-1], path[i])
		}
	}
}

func TestAStarDirectPathWhenClear(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 1000, Y: 500}

	path := runAStar(start, goal, nil, RRTConfig{})

	if len(path) != 2 || path[0] != start || path[1] != goal {
		t.Fatalf("expected [start, goal], got %v", path)
	}
}

func TestAStarGoesAroundRobot(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 2000, Y: 0}
	obstacles := []Obstacle{robotAt(1000, 0)}

	path := runAStar(start, goal, obstacles, RRTConfig{})

	checkPath(t, path, start, goal, obstacles)
	if len(path) < 3 {
		t.Fatalf("expected a detour with at least one waypoint, got %v", path)
	}
}

func TestAStarGoesAroundGoalArea(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 2500, Y: 0}
	obstacles := []Obstacle{rectObstacle(1000, 1500, -500, 500, 100)}

	path := runAStar(start, goal, obstacles, RRTConfig{})

	checkPath(t, path, start, goal, obstacles)
	if len(path) < 3 {
		t.Fatalf("expected a detour with at least one waypoint, got %v", path)
	}
}

func TestAStarPathSegmentsAreClear(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 2000, Y: 0}
	obstacles := wallOfRobots()

	path := runAStar(start, goal, obstacles, RRTConfig{})

	checkPath(t, path, start, goal, obstacles)
}

func TestAStarIsDeterministic(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 2000, Y: 0}
	obstacles := wallOfRobots()

	first := runAStar(start, goal, obstacles, RRTConfig{})
	second := runAStar(start, goal, obstacles, RRTConfig{})

	if !slices.Equal(first, second) {
		t.Fatalf("same input gave different paths:\n%v\n%v", first, second)
	}
}

func TestAStarBlockedGoalReturnsNil(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 1000, Y: 0} // the centre of the robot below
	obstacles := []Obstacle{robotAt(1000, 0)}

	path := runAStar(start, goal, obstacles, RRTConfig{})

	if path != nil {
		t.Fatalf("expected nil for a goal inside a robot, got %v", path)
	}
}

func TestGraphNodesAreOutsideObstacles(t *testing.T) {
	obstacles := append(wallOfRobots(), rectObstacle(3500, 4500, -1000, 1000, 100))
	cfg := RRTConfig{FieldWidth: 9000, FieldHeight: 6000}

	nodes := graphNodes(obstacles, cfg)

	if len(nodes) == 0 {
		t.Fatal("expected some graph nodes")
	}
	for _, node := range nodes {
		if !isNodeValid(node, obstacles, false) {
			t.Errorf("node %v is inside an obstacle", node)
		}
		if clampToPlanningBounds(node, cfg) != node {
			t.Errorf("node %v is off the field", node)
		}
	}
}
