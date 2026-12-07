package action

// Kick fires the kicker without moving.
type Kick struct {
	Id int
	// KickSpeed is the ball speed in m/s.
	KickSpeed float32
}

func (k *Kick) RobotID() int { return k.Id }
