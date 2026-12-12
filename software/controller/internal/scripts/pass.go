package scripts

import (
	"fmt"
	"math"
	"time"

	"github.com/LiU-SeeGoals/controller/internal/ai/activity"
	"github.com/LiU-SeeGoals/controller/internal/info"
	"github.com/LiU-SeeGoals/controller/internal/scripting"
)

type station struct {
	id  info.ID
	pos info.Position
}

const (
	passKickSpeed = 1.5 // m/s

	stationTolerance = 100.0 // mm: how close counts as "on the station"
	headingTolerance = 0.15  // rad: how well the receiver must face the ball

	missedMargin    = 200.0 // mm: ball this much farther than its closest approach = missed
	movingThreshold = 30.0  // mm: ball movement that counts as "still rolling"
	stoppedTime     = 500 * time.Millisecond
	holdTime        = 300 * time.Millisecond

	// A missed ball is only chased once it is slower than this. MoveToBall
	// does not match a rolling ball's speed and tends to bump it away.
	chaseBallSpeed = 0.5 // m/s

	stepTimeout    = 10 * time.Second
	receiveTimeout = 15 * time.Second // includes a possible chase
)

func Pass(s *scripting.Script) {
	passes := 20
	stations := []station{
		{id: info.ID(1), pos: info.Position{X: -1000, Y: 1000}},
		{id: info.ID(3), pos: info.Position{X: 1000, Y: 1000}},
	}

	s.PlaceBall(info.Position{X: -800, Y: 1000})

	// All robots drive to their stations at the same time.
	atStations := s.WaitUntil(func(*info.GameInfo) bool {
		all := true
		for _, st := range stations {
			holdStation(s, st)
			if !onStation(s, st) {
				all = false
			}
		}
		return all
	}, stepTimeout)
	if !atStations {
		fmt.Println("FAIL: robots did not reach their stations")
		return
	}
	fmt.Println("all robots at their stations")

	for i := 0; i < passes; i++ {
		passer := stations[i%len(stations)]
		receiver := stations[(i+1)%len(stations)]
		start := time.Now()
		if !doPass(s, passer, receiver) {
			fmt.Printf("FAIL: pass %d (%d -> %d), %d/%d passes completed\n", i+1, passer.id, receiver.id, i, passes)
			return
		}
		fmt.Printf("pass %d: %d -> %d in %v\n", i+1, passer.id, receiver.id, time.Since(start).Round(100*time.Millisecond))
	}
	fmt.Printf("PASS: %d passes completed\n", passes)
}

func doPass(s *scripting.Script, passer station, receiver station) bool {
	// 1. Receiver on its station and facing the ball.
	ready := s.WaitUntil(func(*info.GameInfo) bool {
		holdStation(s, receiver)
		return onStation(s, receiver) && facingBall(s, receiver.id)
	}, stepTimeout)
	if !ready {
		fmt.Printf("robot %d did not get on its station facing the ball\n", receiver.id)
		return false
	}

	// 2. Kick at the receiver's station: that is where holdStation keeps it,
	// so the target does not depend on where the robot happens to be.
	kick := activity.NewKickBall(s.Team(), passer.id, receiver.pos)
	kick.SetKickSpeed(passKickSpeed)
	s.Do(kick)

	// 3. Passer gets the ball (immediate if it already holds it).
	gotBall := s.WaitUntil(func(*info.GameInfo) bool {
		holdStation(s, receiver)
		return hasBall(s, passer.id)
	}, stepTimeout)
	if !gotBall {
		fmt.Printf("robot %d did not get the ball\n", passer.id)
		return false
	}

	// 4. Ball leaves the passer.
	kickFrom, _ := s.Ball()
	kicked := s.WaitUntil(func(*info.GameInfo) bool {
		holdStation(s, receiver)
		pos, ok := s.Ball()
		return ok && pos.Dist2d(kickFrom) > 100
	}, stepTimeout)
	if !kicked {
		fmt.Printf("robot %d did not kick\n", passer.id)
		return false
	}

	// 5. Passer goes back to its station so it does not chase its own pass.
	holdStation(s, passer)

	// 6. Receiver gets and holds the ball.
	return receive(s, receiver)
}

// receive waits until the receiver has held the ball for holdTime. If the
// pass is missed or stops short, the receiver fetches the ball itself.
func receive(s *scripting.Script, receiver station) bool {
	const (
		waiting = iota // ball on its way
		missed         // ball went past or bounced off, waiting for it to slow down
		chasing        // MoveToBall is fetching it
	)
	phase := waiting

	closest := math.Inf(1)
	lastBallPos, ok := s.Ball()
	if !ok {
		return false
	}
	lastMoved := time.Now()
	var holdingSince time.Time

	startChase := func(reason string) {
		phase = chasing
		fmt.Printf("%s, robot %d fetching it\n", reason, receiver.id)
		s.Do(activity.NewMoveToBall(s.Team(), receiver.id))
	}

	received := s.WaitUntil(func(*info.GameInfo) bool {
		ballPos, ok := s.Ball()
		if !ok {
			return false
		}
		robotPos, ok := s.Robot(receiver.id)
		if !ok {
			return false
		}
		holding := hasBall(s, receiver.id)

		if ballPos.Dist2d(lastBallPos) > movingThreshold {
			lastBallPos = ballPos
			lastMoved = time.Now()
		}
		stopped := time.Since(lastMoved) > stoppedTime

		// Only judge the pass while the receiver does not hold the ball:
		// a held ball also stops moving, and that is not a miss.
		if !holding {
			switch phase {
			case waiting:
				dist := robotPos.Dist2d(ballPos)
				closest = math.Min(closest, dist)
				if dist > closest+missedMargin {
					phase = missed
					fmt.Printf("pass to robot %d missed\n", receiver.id)
				} else if stopped {
					startChase("ball stopped short")
				}
			case missed:
				if ballSpeed(s) < chaseBallSpeed {
					startChase("ball slowed down")
				}
			}
		}

		if phase != chasing {
			holdStation(s, receiver)
		}

		if !holding {
			holdingSince = time.Time{}
			return false
		}
		if holdingSince.IsZero() {
			holdingSince = time.Now()
		}
		return time.Since(holdingSince) > holdTime
	}, receiveTimeout)

	if !received {
		fmt.Printf("robot %d did not get the ball\n", receiver.id)
	}
	return received
}

// holdStation keeps a robot on its station, facing the ball, dribbler on.
func holdStation(s *scripting.Script, robot station) {
	target := robot.pos
	if ballPos, ok := s.Ball(); ok {
		target.Angle = target.AngleToPosition(ballPos)
	}

	act := activity.NewMoveToPosition(s.Team(), robot.id, target)
	act.SetUseRRT(false)
	act.AvoidBall(false)
	act.SetDribble(true)
	s.Do(act)
}

func onStation(s *scripting.Script, robot station) bool {
	pos, ok := s.Robot(robot.id)
	return ok && pos.Dist2d(robot.pos) < stationTolerance
}

func facingBall(s *scripting.Script, id info.ID) bool {
	ballPos, ok := s.Ball()
	if !ok {
		return false
	}
	robotPos, ok := s.Robot(id)
	if !ok {
		return false
	}
	angleToBall := robotPos.AngleToPosition(ballPos)
	return math.Abs(info.NormalizeAngleDelta(robotPos.Angle, angleToBall)) <= headingTolerance
}

func hasBall(s *scripting.Script, id info.ID) bool {
	possessor := s.Game().State.GetBall().GetPossessor()
	return possessor != nil && possessor.GetTeam() == s.Team() && possessor.GetID() == id
}

// ballSpeed is the tracked ball speed in m/s, or 0 if there is no fresh estimate.
func ballSpeed(s *scripting.Script) float64 {
	gi := s.Game()
	vel, ok := gi.State.GetTrackedBall().GetFreshTrackedVelocity(gi.Now(), 200*time.Millisecond)
	if !ok {
		return 0
	}
	return vel.Norm2d()
}
