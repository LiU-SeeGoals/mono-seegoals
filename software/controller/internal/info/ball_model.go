package info

// BallRollingDecel is the assumed deceleration of a rolling ball in m/s².
const BallRollingDecel = 0.4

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
