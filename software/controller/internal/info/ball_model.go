package info

import "math"

// BallRollingDecel is the deceleration of a rolling ball in m/s².
// 0.72 is measured in the ER-Force sim (roll distance v0²/2a, v0 0.5–2 m/s);
// measure again on the real field.
const BallRollingDecel = 0.72

// PredictBallPosition returns where a ball at pos (mm) moving with vel (m/s)
// is after t seconds. Friction slows it at BallRollingDecel until it stops.
func PredictBallPosition(pos, vel Position, t float64) Position {
	// Speed is the length of the velocity vector: √(x² + y²).
	speed := vel.Norm2d()
	if speed == 0 || t <= 0 {
		return pos // a still ball has no direction (and we must not divide by 0)
	}

	// The ball stops once its speed has dropped to 0; after that it stays put.
	// Without this clamp the parabola below would roll it backwards.
	stopTime := speed / BallRollingDecel
	if t > stopTime {
		t = stopTime
	}

	// Distance rolled under constant deceleration: s = v·t − ½·a·t².
	dist := (speed*t - 0.5*BallRollingDecel*t*t) * 1000 // m → mm

	// vel/speed is the unit vector (length 1): the direction without the speed.
	// Scaling it by dist gives a displacement of length dist along that
	// direction, e.g. vel (3,4) → unit (0.6,0.8) → ×2450 mm → (1470,1960).
	pos.X += vel.X / speed * dist
	pos.Y += vel.Y / speed * dist
	return pos
}

const (
	interceptStep    = 0.05 // s between checked points on the ball's path
	interceptHorizon = 3.0  // s, how far ahead we look
)

// BallInterceptPoint returns the first point on the ball's path that a robot
// at robotPos, driving straight at robotSpeed (m/s), reaches no later than
// the ball, and the time in seconds until they meet there. If the robot is
// never in time within interceptHorizon, it returns where the ball stops.
func BallInterceptPoint(robotPos, ballPos, ballVel Position, robotSpeed float64) (Position, float64) {
	steps := int(interceptHorizon / interceptStep)
	for i := 0; i <= steps; i++ {
		t := float64(i) * interceptStep // multiply, not t += step, so no rounding drift
		p := PredictBallPosition(ballPos, ballVel, t)
		robotTime := robotPos.Dist2d(p) / 1000 / robotSpeed // mm → m, then m ÷ m/s = s
		if robotTime <= t {
			return p, t // robot gets here first (or at the same time)
		}
	}

	// Too slow everywhere: go to where the ball comes to rest.
	stop := PredictBallPosition(ballPos, ballVel, math.Inf(1))
	return stop, robotPos.Dist2d(stop) / 1000 / robotSpeed
}
