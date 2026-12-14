package info

import (
	"math"
	"testing"
)

func checkPos(t *testing.T, got Position, wantX, wantY float64) {
	t.Helper()
	if math.Abs(got.X-wantX) > 1e-6 || math.Abs(got.Y-wantY) > 1e-6 {
		t.Errorf("got (%.3f, %.3f), want (%.3f, %.3f)", got.X, got.Y, wantX, wantY)
	}
}

func TestPredictBallStillBallStaysPut(t *testing.T) {
	got := PredictBallPosition(Position{X: 100, Y: 200}, Position{}, 2)
	checkPos(t, got, 100, 200)
}

func TestPredictBallRollingSlowsDown(t *testing.T) {
	// 2 m/s along x for 1 s: 2·1 − ½·0.4·1² = 1.8 m.
	got := PredictBallPosition(Position{}, Position{X: 2}, 1)
	checkPos(t, got, 1800, 0)
}

func TestPredictBallStopsAndStays(t *testing.T) {
	// 0.4 m/s stops after 1 s, having rolled ½·0.4·1² = 0.2 m.
	vel := Position{Y: -0.4}
	checkPos(t, PredictBallPosition(Position{}, vel, 1), 0, -200)
	checkPos(t, PredictBallPosition(Position{}, vel, 5), 0, -200)
}

func TestPredictBallDiagonalKeepsDirection(t *testing.T) {
	// 3-4-5 triangle: speed 5 m/s, 0.5 s → 5·0.5 − ½·0.4·0.25 = 2.45 m.
	got := PredictBallPosition(Position{}, Position{X: 3, Y: 4}, 0.5)
	checkPos(t, got, 2450*0.6, 2450*0.8)
}
