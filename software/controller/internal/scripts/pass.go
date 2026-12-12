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
	id info.ID
	pos info.Position
}

const (
	missedMargin    = 200.0
	movingThreshold = 30.0
	stoppedTime     = 500 * time.Millisecond
	holdTime 		= 500 * time.Millisecond
)

func Pass(s *scripting.Script) {
	passes := 20
	stations := []station{
		{id: info.ID(1), pos: info.Position{X: -1000, Y: 1000}},
		{id: info.ID(3), pos: info.Position{X: 1000, Y: 1000}},
	}
	
	s.PlaceBall(info.Position{X: -800, Y: 1000})
	for _, robot := range stations {
		moveAct := activity.NewMoveToPosition(s.Team(), robot.id, robot.pos)
		s.Do(moveAct)
		arrived := s.WaitUntil(func(*info.GameInfo) bool {
			pos, ok := s.Robot(robot.id)
			return ok && pos.Dist2d(robot.pos) < reached
		}, 10*time.Second)
		s.Stop(robot.id)
		if !arrived {
			fmt.Println("FAIL: didn't arrive to starting position")
			return
		}
		s.Wait(pause)
	}

	fmt.Println("All robots at their stations")

	for i := 0; i < passes; i++ {
		if !doPass(s, stations[i % len(stations)], stations[(i + 1) % len(stations)]) { return }
	}
}

func doPass(s *scripting.Script, passer station, receiver station) bool {
	limit := 10*time.Second

	receiverReady := s.WaitUntil(func(*info.GameInfo) bool {
		faceBall(s, receiver)
		return isReadyToReceive(s, receiver.id)
	}, limit)
	if !receiverReady {
		fmt.Println("FAIL: receiver did not manage to face the ball")
		return false
	}
	fmt.Println("PASS: receiver is facing the ball")

	receiverPos, ok := s.Robot(receiver.id)
	if !ok { return false }

	kick := activity.NewKickBall(s.Team(), passer.id, receiverPos)
	kick.SetKickSpeed(1.5)
	s.Do(kick)

	passerHasBall := s.WaitUntil(func(*info.GameInfo) bool {
		faceBall(s, receiver)
		return hasBall(s, passer.id)
	}, limit)
	if !passerHasBall {
		fmt.Println("FAIL: passer did not reach the ball")
		return false
	}
	fmt.Println("PASS: passer has the ball")

	kickFrom, _ := s.Ball()
	kicked := s.WaitUntil(func(*info.GameInfo) bool {
		faceBall(s, receiver)
		pos, ok := s.Ball()
		return ok && pos.Dist2d(kickFrom) > 100
	}, limit)

	if !kicked {
		fmt.Printf("FAIL: ball not kicked within %v\n", limit)
		return false
	} 
	fmt.Printf("PASS: ball kicked to robot %v\n", receiver.id)
	faceBall(s, passer)

	chasing := false
	closest := math.Inf(1)
	lastMoved := time.Now()
	lastBallPos, ok := s.Ball()
	if !ok { return false }

	possessionTime := time.Time{}
	passReceived := s.WaitUntil(func(*info.GameInfo) bool {
		ballPos, ok := s.Ball()
		if !ok { return false }

		receiverPos, ok := s.Robot(receiver.id)
		if !ok { return false }

		currentDist := receiverPos.Dist2d(ballPos)
		if !chasing {
			if currentDist < closest { 
				closest = currentDist 
			}
			missed := currentDist > closest + missedMargin

			if  ballPos.Dist2d(lastBallPos) > movingThreshold {
				lastBallPos = ballPos
				lastMoved = time.Now()
			}

			stopped := time.Since(lastMoved) > stoppedTime

			if missed || stopped {
				chasing = true
				fmt.Printf("pass missed, robot %d chasing\n", receiver.id)
				s.Do(activity.NewMoveToBall(s.Team(), receiver.id))
			}
		}

		if !chasing {
			faceBall(s, receiver)
		}

		if !hasBall(s, receiver.id) {
			possessionTime = time.Time{}
			return false
		}
		if possessionTime.IsZero() {
			possessionTime = time.Now()
		}
		return time.Since(possessionTime) > holdTime
	}, limit)
	if !passReceived {
		fmt.Println("FAIL: ball not passed")
		return false
	}
	fmt.Println("PASS: ball successfully passed")

	return true
}

func hasBall(s *scripting.Script, receiver info.ID) bool {
	possessor := s.Game().State.Ball.GetPossessor()
	return possessor != nil && possessor.GetTeam() == s.Team() && possessor.GetID() == receiver
}

func faceBall(s *scripting.Script, receiver station) {
	ballPos, ok := s.Ball()
	if !ok { return }
	
	receiver.pos.Angle = receiver.pos.AngleToPosition(ballPos)

	act := activity.NewMoveToPosition(s.Team(), receiver.id, receiver.pos)
	act.SetUseRRT(false)
	act.AvoidBall(false)
	act.SetDribble(true)
	s.Do(act)
}

func isReadyToReceive(s *scripting.Script, receiver info.ID) bool {
	ballPos, ok := s.Ball()
	if !ok { return false }

	receiverPos, ok := s.Robot(receiver)
	if !ok { return false }

	angleToBall := receiverPos.AngleToPosition(ballPos)

	return math.Abs(info.NormalizeAngleDelta(receiverPos.Angle, angleToBall)) <= 0.1
}