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
	// 2 m/s along x for 1 s: 2·1 − ½·0.72·1² = 1.64 m.
	got := PredictBallPosition(Position{}, Position{X: 2}, 1)
	checkPos(t, got, 1640, 0)
}

func TestPredictBallStopsAndStays(t *testing.T) {
	// 0.72 m/s stops after 1 s, having rolled ½·0.72·1² = 0.36 m.
	vel := Position{Y: -0.72}
	checkPos(t, PredictBallPosition(Position{}, vel, 1), 0, -360)
	checkPos(t, PredictBallPosition(Position{}, vel, 5), 0, -360)
}

func TestPredictBallDiagonalKeepsDirection(t *testing.T) {
	// 3-4-5 triangle: speed 5 m/s, 0.5 s → 5·0.5 − ½·0.72·0.25 = 2.41 m.
	got := PredictBallPosition(Position{}, Position{X: 3, Y: 4}, 0.5)
	checkPos(t, got, 2410*0.6, 2410*0.8)
}

func TestInterceptStillBall(t *testing.T) {
	// Still ball 1 m away, robot 2 m/s → meet at the ball after 0.5 s.
	p, at := BallInterceptPoint(Position{}, Position{X: 1000}, Position{}, 2)
	checkPos(t, p, 1000, 0)
	if math.Abs(at-0.5) > 1e-9 {
		t.Errorf("time %.3f, want 0.5", at)
	}
}

func TestInterceptBallComingTowardsRobot(t *testing.T) {
	// Ball 2 m away rolling at us with 2 m/s, robot 2 m/s: meet in between,
	// well before the 1 s a still ball would take.
	p, at := BallInterceptPoint(Position{}, Position{X: 2000}, Position{X: -2}, 2)
	if p.X <= 0 || p.X >= 2000 || p.Y != 0 {
		t.Errorf("meeting point (%.1f, %.1f) not between robot and ball", p.X, p.Y)
	}
	if at >= 1 {
		t.Errorf("time %.2f, want < 1 s", at)
	}
}

func TestInterceptBallTooFastGoesToStopPoint(t *testing.T) {
	// 1.5 m/s stops after 2.08 s at 100 + 1.5²/(2·0.72) m = 1662.5 mm.
	// A 0.5 m/s robot never catches it in time, so it goes to the stop point.
	p, at := BallInterceptPoint(Position{}, Position{X: 100}, Position{X: 1.5}, 0.5)
	checkPos(t, p, 1662.5, 0)
	if math.Abs(at-3.325) > 1e-9 {
		t.Errorf("time %.3f, want 3.325", at)
	}
}

func TestInterceptBallPassingSideways(t *testing.T) {
	// Ball 1 m to the side, rolling along x: cut it off ahead, not chase behind.
	ball := Position{Y: 1000}
	p, at := BallInterceptPoint(Position{}, ball, Position{X: 1}, 2)
	if p.X <= ball.X || p.Y != 1000 {
		t.Errorf("meeting point (%.1f, %.1f), want ahead of the ball on y=1000", p.X, p.Y)
	}
	if robotTime := (&Position{}).Dist2d(p) / 1000 / 2; robotTime > at {
		t.Errorf("robot needs %.3f s but meets at %.3f s", robotTime, at)
	}
}
