package pathplanner

import (
	"testing"

	"github.com/LiU-SeeGoals/controller/internal/info"
)

func TestAStarDirectPathWhenClear(t *testing.T) {
	start := info.Position{X: 0, Y: 0}
	goal := info.Position{X: 1000, Y: 500}

	path := runAStar(start, goal, nil, RRTConfig{})

	if len(path) != 2 || path[0] != start || path[1] != goal {
		t.Fatalf("expected [start, goal], got %v", path)
	}
}

func TestAStarGoesAroundRobot(t *testing.T) {
	t.Skip("TODO: robot between start and goal → path bends around it")
}

func TestAStarGoesAroundGoalArea(t *testing.T) {
	t.Skip("TODO: rectangle obstacle between start and goal → path uses its corners")
}

func TestAStarPathSegmentsAreClear(t *testing.T) {
	t.Skip("TODO: every segment of the result passes IsPathClear")
}

func TestAStarIsDeterministic(t *testing.T) {
	t.Skip("TODO: same input twice → identical path")
}

func TestAStarBlockedGoalReturnsNil(t *testing.T) {
	t.Skip("TODO: goal unreachable → nil")
}

func TestGraphNodesAreOutsideObstacles(t *testing.T) {
	t.Skip("TODO: every node from graphNodes passes isNodeValid")
}
