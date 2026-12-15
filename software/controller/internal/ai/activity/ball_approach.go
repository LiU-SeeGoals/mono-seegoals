package activity

import (
	"math"
	"time"

	"github.com/LiU-SeeGoals/controller/internal/info"
)

const (
	maxMarginToBall      = 90.0
	ballPushMargin       = -10.0
	captureMarginToBall  = 40.0
	offCenterOrbitMargin = 30.0
	captureLineTolerance = info.DribblerHalfWidth + info.BallRadius - 0.5
	// Wider than the strict kick-center diagnostic, but narrow enough to avoid
	// handing a ball at the edge of the dribbler corridor to KickBall.
	alignTransitionLateralTolerance = 30.0
	capturePoseTolerance            = 35.0
	nearBallOrbitRetainDist         = 300.0
	minAroundBallMoveTrigger        = 1.0
	aroundBallMinLinearSpeed        = 0.5
	// Keep the orbit carrot far enough ahead that the position controller
	// commands useful tangential speed while the robot has substantial
	// rotation remaining. Small final corrections are still limited by the
	// remaining angle below.
	aroundBallShiftAngle     = 1.5
	maxTargetOrientationStep = 0.6
	roughAngleTolerance      = 0.05
	ballLookaheadSec         = 0.2
	minRollingBallSpeed      = 0.3
	trackedBallMaxAge        = 200 * time.Millisecond

	alignLineFloorSideSpeed = 0.5 * alignLineMaxSideSpeed

	aroundBallBodyRadius       = 90.0
	aroundBallChordClearance   = aroundBallBodyRadius + info.BallRadius + 30.0
	aroundBallInsideShiftAngle = 0.7

	aroundBallRobotClearance = 180.0
	aroundBallDetourMargin   = 30.0
	aroundBallRobotMaxAgeMs  = 200
)

// PredictedBallPos returns the predicted position of a recently tracked moving ball.
func PredictedBallPos(gi *info.GameInfo, lookaheadSec float64) info.Position {
	freshState, ok := gi.State.GetTrackedBall().GetFreshBallState(gi.Now(), trackedBallMaxAge)

	if ok && freshState.Velocity.Norm2d() >= minRollingBallSpeed {
		freshState.Position.X += freshState.Velocity.X * 1000 * lookaheadSec
		freshState.Position.Y += freshState.Velocity.Y * 1000 * lookaheadSec
		return freshState.Position
	}

	ballPos, _ := gi.State.GetBall().GetEstimatedPosition()
	return ballPos
}

const (
	interceptRobotSpeed = 1.0 // m/s, sim limit (SIM_MAX_LINEAR_MPS); tune for real robots
	// Position error grows with look-ahead (velocity error × t), so never aim
	// further ahead than this even if the meeting point is later.
	interceptMaxLookahead = 1.0 // s
)

// InterceptBallPos returns where the robot should meet the ball: the first
// point on its friction-slowed path the robot reaches in time. A still or
// untracked ball is returned where it is.
func InterceptBallPos(gi *info.GameInfo, robotPos info.Position) info.Position {
	fresh, ok := gi.State.GetTrackedBall().GetFreshBallState(gi.Now(), trackedBallMaxAge)
	if ok && fresh.Velocity.Norm2d() >= minRollingBallSpeed {
		p, t := info.BallInterceptPoint(robotPos, fresh.Position, fresh.Velocity, interceptRobotSpeed)
		if t > interceptMaxLookahead {
			p = info.PredictBallPosition(fresh.Position, fresh.Velocity, interceptMaxLookahead)
		}
		return p
	}
	ballPos, _ := gi.State.GetBall().GetEstimatedPosition()
	return ballPos
}

func kickerStandoffDist(margin float64) float64 {
	return info.Center2DribblerDist + info.BallRadius + margin
}

func alignmentMargin(headingErr float64) float64 {
	frac := math.Min(1, math.Abs(headingErr)/(math.Pi/4))
	return ballPushMargin + (maxMarginToBall-ballPushMargin)*frac
}

func captureOrbitMargin(headingErr float64, approachReady bool, keepWide bool) float64 {
	margin := alignmentMargin(headingErr)
	if !approachReady {
		return math.Max(margin, captureMarginToBall)
	}
	if keepWide {
		return math.Max(margin, offCenterOrbitMargin)
	}
	return margin
}

func behindBallHalfPlane(ballPos, robotPos, target info.Position) bool {
	toTargetX := target.X - ballPos.X
	toTargetY := target.Y - ballPos.Y
	toRobotX := robotPos.X - ballPos.X
	toRobotY := robotPos.Y - ballPos.Y
	return toTargetX*toRobotX+toTargetY*toRobotY < 0
}

func lineErrorToTarget(pos, ballPos, target info.Position) (float64, float64, bool) {
	targetDir := target.Sub(&ballPos)
	targetDir.Z = 0
	targetDir.Angle = 0
	if targetDir.Norm2d() < 1 {
		return 0, 0, false
	}
	targetDir = targetDir.Normalize2d()
	posFromBall := pos.Sub(&ballPos)
	alongLine := posFromBall.X*targetDir.X + posFromBall.Y*targetDir.Y
	sideError := math.Abs(posFromBall.X*targetDir.Y - posFromBall.Y*targetDir.X)
	return alongLine, sideError, true
}

func sideSpeedToLine(vel, ballPos, target info.Position) float64 {
	dx := target.X - ballPos.X
	dy := target.Y - ballPos.Y
	norm := math.Hypot(dx, dy)
	if norm < 1 {
		return 0
	}
	return (vel.Y*dx - vel.X*dy) / norm
}

func captureApproachReady(robotPos, ballPos, target info.Position, headingErr float64) bool {
	alongLine, sideError, ok := lineErrorToTarget(robotPos, ballPos, target)
	if !ok {
		return false
	}
	return sideError < captureLineTolerance &&
		alongLine < -info.Center2DribblerDist &&
		headingErr < 2*roughAngleTolerance
}

func capturePoseReady(robotPos, ballPos, target info.Position, headingErr float64) bool {
	capturePos := behindBallDest(ballPos, target, captureMarginToBall)
	return captureApproachReady(robotPos, ballPos, target, headingErr) &&
		robotPos.Dist2d(capturePos) < capturePoseTolerance
}

func behindBallDest(ballPos, target info.Position, margin float64) info.Position {
	dx := target.X - ballPos.X
	dy := target.Y - ballPos.Y
	norm := math.Hypot(dx, dy)
	if norm < 1 {
		return ballPos
	}
	dist := kickerStandoffDist(margin)
	return info.Position{
		X:     ballPos.X - dx/norm*dist,
		Y:     ballPos.Y - dy/norm*dist,
		Angle: math.Atan2(dy, dx),
	}
}

func aroundBallDest(ballPos, botPos, dest info.Position, minMargin float64) info.Position {
	ball2BotAngle := ballPos.AngleToPosition(botPos)
	ball2DestAngle := ballPos.AngleToPosition(dest)
	remaining := info.NormalizeAngleDelta(ball2BotAngle, ball2DestAngle)

	relMargin := maxMarginToBall * math.Abs(remaining) / math.Pi
	if relMargin < 10 {
		relMargin = 0
	}
	distance := kickerStandoffDist(minMargin + relMargin)

	if ballPos.Dist2d(botPos) > 300 {
		abX := dest.X - botPos.X
		abY := dest.Y - botPos.Y
		denom := abX*abX + abY*abY
		if denom > 1e-9 {
			t := ((ballPos.X-botPos.X)*abX + (ballPos.Y-botPos.Y)*abY) / denom
			if t > 0 && t < 1 {
				footX := botPos.X + t*abX
				footY := botPos.Y + t*abY
				norm := math.Hypot(footX-ballPos.X, footY-ballPos.Y)
				if norm > 1e-9 {
					return info.Position{
						X:     ballPos.X + (footX-ballPos.X)/norm*distance,
						Y:     ballPos.Y + (footY-ballPos.Y)/norm*distance,
						Angle: dest.Angle,
					}
				}
			}
		}
	}

	shiftMag := math.Min(math.Abs(remaining), aroundBallShiftAngle)
	shiftMag = chordSafeShift(ballPos.Dist2d(botPos), distance, shiftMag)
	shift := -math.Copysign(shiftMag, remaining)
	bearing := ball2BotAngle + shift
	return info.Position{
		X:     ballPos.X + distance*math.Cos(bearing),
		Y:     ballPos.Y + distance*math.Sin(bearing),
		Angle: dest.Angle,
	}
}

func chordClearance(r1, r2, angle float64) float64 {
	chord := math.Sqrt(math.Max(0, r1*r1+r2*r2-2*r1*r2*math.Cos(angle)))
	if chord < 1e-9 {
		return math.Min(r1, r2)
	}
	foot := (r1*r1 - r1*r2*math.Cos(angle)) / chord
	if foot <= 0 || foot >= chord {
		return math.Min(r1, r2)
	}
	return r1 * r2 * math.Sin(angle) / chord
}

func chordSafeShift(botRadius, carrotRadius, shift float64) float64 {
	if chordClearance(botRadius, carrotRadius, shift) >= aroundBallChordClearance {
		return shift
	}
	if math.Min(botRadius, carrotRadius) <= aroundBallChordClearance {
		return math.Min(shift, aroundBallInsideShiftAngle)
	}
	lo, hi := 0.0, shift
	for i := 0; i < 30; i++ {
		mid := (lo + hi) / 2
		if chordClearance(botRadius, carrotRadius, mid) >= aroundBallChordClearance {
			lo = mid
		} else {
			hi = mid
		}
	}
	return lo
}

func aroundBallLinearSpeed(botPos, dest, ballPos, target info.Position) float64 {
	moveDist := botPos.Dist2d(dest)
	if moveDist < minAroundBallMoveTrigger {
		return 0
	}
	_, sideErr, ok := lineErrorToTarget(botPos, ballPos, target)
	if !ok || sideErr > alignLineExitTolerance || !behindBallHalfPlane(ballPos, botPos, target) {
		return aroundBallMinLinearSpeed
	}
	sideMove := math.Abs(sideSpeedToLine(info.Position{X: dest.X - botPos.X, Y: dest.Y - botPos.Y}, ballPos, target))
	if sideMove*aroundBallMinLinearSpeed > alignLineFloorSideSpeed*moveDist {
		return 0
	}
	return aroundBallMinLinearSpeed
}

func steppedOrientation(botPos, ballPos info.Position, finalOrientation float64) float64 {
	currentDirection := botPos.AngleToPosition(ballPos)
	return limitedOrientationStep(currentDirection, finalOrientation, maxTargetOrientationStep)
}

func limitedOrientationStep(currentOrientation, finalOrientation, maxStep float64) float64 {
	diff := info.NormalizeAngleDelta(finalOrientation, currentOrientation)
	return currentOrientation + math.Copysign(math.Min(maxStep, math.Abs(diff)), diff)
}

func nearbyRobotPositions(team info.Team, id info.ID, gi *info.GameInfo) []info.Position {
	now := gi.State.GetMessageReceivedTime()
	positions := make([]info.Position, 0, 2*int(info.TEAM_SIZE))
	for _, t := range []info.Team{info.Blue, info.Yellow} {
		robots := gi.State.GetTeam(t)
		if robots == nil {
			continue
		}
		for _, robot := range robots {
			if robot == nil || (t == team && robot.GetID() == id) {
				continue
			}
			pos, seenAt, err := robot.GetPositionTime()
			if err != nil || now-seenAt > aroundBallRobotMaxAgeMs {
				continue
			}
			positions = append(positions, pos)
		}
	}
	return positions
}

func avoidRobotsOnApproach(team info.Team, id info.ID, myPos, dest info.Position, gi *info.GameInfo) info.Position {
	return deflectAroundRobots(myPos, dest, nearbyRobotPositions(team, id, gi))
}

func deflectAroundRobots(myPos, dest info.Position, robots []info.Position) info.Position {
	for _, robot := range robots {
		if dest.Dist2d(robot) < aroundBallRobotClearance {
			dest = pushOutOfRobot(dest, myPos, robot)
		}
	}

	blocker, blocked := firstBlockingRobot(myPos, dest, robots)
	if !blocked {
		return dest
	}

	toBlockerX := blocker.X - myPos.X
	toBlockerY := blocker.Y - myPos.Y
	dist := math.Hypot(toBlockerX, toBlockerY)
	if dist < 1e-9 {
		return dest
	}
	dirX, dirY := toBlockerX/dist, toBlockerY/dist
	perpX, perpY := -dirY, dirX
	if (dest.X-myPos.X)*perpX+(dest.Y-myPos.Y)*perpY < 0 {
		perpX, perpY = -perpX, -perpY
	}
	radius := aroundBallRobotClearance + aroundBallDetourMargin
	if dist <= radius {
		return info.Position{
			X:     myPos.X + perpX*radius,
			Y:     myPos.Y + perpY*radius,
			Angle: dest.Angle,
		}
	}
	sinA := radius / dist
	cosA := math.Sqrt(1 - sinA*sinA)
	tangentLen := dist * cosA
	return info.Position{
		X:     myPos.X + (dirX*cosA+perpX*sinA)*tangentLen,
		Y:     myPos.Y + (dirY*cosA+perpY*sinA)*tangentLen,
		Angle: dest.Angle,
	}
}

func pushOutOfRobot(dest, myPos, robot info.Position) info.Position {
	dx := dest.X - robot.X
	dy := dest.Y - robot.Y
	norm := math.Hypot(dx, dy)
	if norm < 1e-9 {
		dx = myPos.X - robot.X
		dy = myPos.Y - robot.Y
		norm = math.Hypot(dx, dy)
		if norm < 1e-9 {
			return dest
		}
	}
	dest.X = robot.X + dx/norm*aroundBallRobotClearance
	dest.Y = robot.Y + dy/norm*aroundBallRobotClearance
	return dest
}

func firstBlockingRobot(myPos, dest info.Position, robots []info.Position) (info.Position, bool) {
	abX := dest.X - myPos.X
	abY := dest.Y - myPos.Y
	lenSq := abX*abX + abY*abY
	if lenSq < 1e-9 {
		return info.Position{}, false
	}

	best := info.Position{}
	bestT := math.Inf(1)
	for _, robot := range robots {
		acX := robot.X - myPos.X
		acY := robot.Y - myPos.Y
		t := (acX*abX + acY*abY) / lenSq
		if t <= 0 {
			continue
		}
		closestT := math.Min(t, 1)
		dx := robot.X - (myPos.X + closestT*abX)
		dy := robot.Y - (myPos.Y + closestT*abY)
		if dx*dx+dy*dy >= aroundBallRobotClearance*aroundBallRobotClearance {
			continue
		}
		if t < bestT {
			best, bestT = robot, t
		}
	}
	return best, !math.IsInf(bestT, 1)
}
