package activity

import (
	"fmt"
	"math"
	"sync"

	"github.com/LiU-SeeGoals/controller/internal/action"
	"github.com/LiU-SeeGoals/controller/internal/info"
)

const (
	defaultKickBallSpeed = 3.0

	// Far approach: beyond kickFarApproachDist [mm] we stage behind the ball
	// with path planning rather than orbiting around it.
	kickFarApproachDist     = 600.0
	kickStagingClearance    = 500.0
	kickBehindBallClearance = 300.0
	kickTurnToTargetDist    = 180.0
	kickMinBehindBall       = 120.0
	kickFarAlignDoneDist    = 90.0

	// Strike phase: once aligned behind the ball on the kick line within
	// kickStrikeEnterDist [mm], drive straight along the kick line through the
	// ball with the kicker armed. The robot's IR sensor (or simulator contact)
	// fires at the exact moment of impact.
	kickStrikeEnterDist            = 220.0
	kickStrikeExitDist             = 280.0
	kickRailLookahead              = 40.0
	kickDriveThrough               = 80.0
	kickStrikeExitLateralTolerance = 45.0

	// Require two consecutive aligned frames before arming: rejects 1-frame
	// vision glitches and guarantees at least one MoveTo(Dribble=false) frame
	// reaches real robots before ACTION_TYPE_KICK (which preserves dribbler
	// state in firmware).
	kickArmConfirmFrames = 2

	// Achieved: ball moved at least this far [mm] from where striking armed.
	kickDoneBallDist = 200.0

	// ContinueFrom carries strike state over only when targeting the same spot.
	kickContinueTolerance = 100.0
)

// KickBall approaches the ball, orbits onto the kick line, and drives straight
// through the ball with the kicker armed for IR-triggered (or sim contact)
// firing. When constructed with NewAlign (alignOnly=true), it stops after
// lining up without arming or driving through the ball.
type KickBall struct {
	team              info.Team
	id                info.ID
	to                info.Position
	alignOnly         bool
	useRRT            bool
	avoidBall         bool
	allowGoalArea     bool
	allowOutsideField bool
	allowBehindGoal   bool
	kickSpeed         float32
	kickAngle         float32
	latch             *AlignLatch
	latchOwned        bool
	move              *MoveToPosition

	stateMu       sync.Mutex
	striking      bool
	confirmFrames int
	hasArmed      bool
	kickOrigin    info.Position
}

func NewKickBall(team info.Team, id info.ID, to info.Position) *KickBall {
	return &KickBall{
		team:              team,
		id:                id,
		to:                to,
		useRRT:            true,
		avoidBall:         true,
		allowOutsideField: true,
		kickSpeed:         defaultKickBallSpeed,
		latch:             &AlignLatch{},
	}
}

// NewAlign builds an align-only KickBall that lines up behind the ball toward
// to without arming the kicker or driving through the ball.
func NewAlign(team info.Team, id info.ID, to info.Position) *KickBall {
	act := NewKickBall(team, id, to)
	act.alignOnly = true
	act.kickSpeed = 0
	return act
}

func (m *KickBall) String() string {
	if m.alignOnly {
		return fmt.Sprintf("AlignBall(%d)", m.id)
	}
	return fmt.Sprintf("KickBall(%d)", m.id)
}

func (m *KickBall) GetID() info.ID {
	return m.id
}

// SetDirect toggles direct approach (bypassing RRT and ball avoidance while
// far from the ball, used when contesting a ball with nearby opponents or for
// goalie dead-ball clears).
func (m *KickBall) SetDirect(direct bool) {
	m.useRRT = !direct
	m.avoidBall = !direct
}

func (m *KickBall) SetLatch(latch *AlignLatch) {
	if latch != nil {
		m.latch = latch
		m.latchOwned = true
	}
}

func (m *KickBall) AllowGoalArea(allow bool) {
	m.allowGoalArea = allow
}

func (m *KickBall) AllowOutsideField(allow bool) {
	m.allowOutsideField = allow
}

func (m *KickBall) AllowBehindGoalLine(allow bool) {
	m.allowBehindGoal = allow
}

func (m *KickBall) SetKickSpeed(speed float32) {
	if !m.alignOnly {
		m.kickSpeed = speed
	}
}

func (m *KickBall) SetKickAngle(angle float32) {
	m.kickAngle = angle
}

// ContinueFrom carries the inner move, alignment latch, and (for the same kick
// target) strike state across frames when callers recreate the activity.
func (m *KickBall) ContinueFrom(previous Activity) {
	prev, ok := previous.(*KickBall)
	if !ok || prev == nil || prev == m || prev.team != m.team || prev.id != m.id {
		return
	}
	m.move = prev.move
	if !m.latchOwned && !prev.latchOwned {
		m.latch = prev.latch
	}
	if prev.alignOnly != m.alignOnly || prev.to.Dist2d(m.to) > kickContinueTolerance {
		return
	}

	prev.stateMu.Lock()
	striking, confirmFrames, hasArmed, kickOrigin := prev.striking, prev.confirmFrames, prev.hasArmed, prev.kickOrigin
	prev.stateMu.Unlock()

	m.stateMu.Lock()
	m.striking = striking
	m.confirmFrames = confirmFrames
	m.hasArmed = hasArmed
	m.kickOrigin = kickOrigin
	m.stateMu.Unlock()
}

func (m *KickBall) GetAction(gi *info.GameInfo) action.Action {
	robot := gi.State.GetTeam(m.team)[m.id]
	if robot == nil {
		return NewStop(m.id).GetAction(gi)
	}
	myPos, err := robot.GetPosition()
	if err != nil {
		return NewStop(m.id).GetAction(gi)
	}

	ballPos := m.ballPos(gi)
	ballToTarget := info.Sub(info.Vec2{X: m.to.X, Y: m.to.Y}, info.Vec2{X: ballPos.X, Y: ballPos.Y})
	if ballToTarget.Norm() < 1 {
		return m.holdAction(myPos, myPos.Angle)
	}
	kickAngle := ballToTarget.Angle()
	headingErr := math.Abs(info.NormalizeAngleDelta(kickAngle, myPos.Angle))

	// Post-kick hold: once we have armed and the ball launches away, stop
	// driving and disarm so we do not chase our own shot or double-touch.
	if !m.alignOnly && m.ballMoving(gi) {
		m.stateMu.Lock()
		holdAfterKick := m.striking && m.hasArmed
		m.stateMu.Unlock()
		if holdAfterKick {
			return m.holdAction(myPos, kickAngle)
		}
	}

	if !m.nearBall(myPos, ballPos, gi) {
		m.resetStrike()
		return m.farApproachAction(gi, robot, myPos, ballPos, kickAngle, headingErr)
	}

	return m.nearBallAction(gi, robot, myPos, ballPos, kickAngle, headingErr)
}

func (m *KickBall) Achieved(gi *info.GameInfo) bool {
	if !m.alignOnly {
		m.stateMu.Lock()
		hasArmed, origin := m.hasArmed, m.kickOrigin
		m.stateMu.Unlock()
		if !hasArmed {
			return false
		}
		ballPos, err := gi.State.GetBall().GetEstimatedPosition()
		return err == nil && ballPos.Dist2d(origin) > kickDoneBallDist
	}

	if !m.ballTrusted(gi) {
		return false
	}
	robot := gi.State.GetTeam(m.team)[m.id]
	if robot == nil {
		return false
	}
	myPos, err := robot.GetPosition()
	if err != nil {
		return false
	}
	ballPos := m.ballPos(gi)
	kickAngle := ballPos.AngleToPosition(m.to)
	headingErr := math.Abs(info.NormalizeAngleDelta(kickAngle, myPos.Angle))

	if m.nearBall(myPos, ballPos, gi) {
		along, sideErr, lineOK := lineErrorToTarget(myPos, ballPos, m.to)
		_, lateral, offsetOK := robot.BallLocalOffset(ballPos)
		return lineOK &&
			myPos.Dist2d(ballPos) < kickStrikeEnterDist &&
			m.onKickLine(gi, robot, ballPos, along, sideErr, headingErr) &&
			offsetOK &&
			math.Abs(lateral) <= alignTransitionLateralTolerance
	}

	behindTarget := m.behindPoint(ballPos, kickBehindBallClearance)
	isBehind, onPassLine := m.passLineChecks(myPos, ballPos)
	return myPos.Dist2d(behindTarget) < kickFarAlignDoneDist &&
		headingErr < roughAngleTolerance &&
		isBehind &&
		onPassLine
}

func (m *KickBall) farApproachAction(
	gi *info.GameInfo,
	robot *info.Robot,
	myPos, ballPos info.Position,
	kickAngle, headingErr float64,
) action.Action {
	behindTarget := m.behindPoint(ballPos, kickBehindBallClearance)
	stagingTarget := m.behindPoint(ballPos, kickStagingClearance)

	isBehindBall, _ := m.passLineChecks(myPos, ballPos)
	moveTarget := behindTarget
	useRRT := m.useRRT
	avoidBall := m.avoidBall
	if !isBehindBall {
		moveTarget = stagingTarget
	} else {
		useRRT = false
		avoidBall = false
	}

	moveTo := continueMove(m.move, m.team, m.id, moveTarget)
	m.move = moveTo
	moveTo.SetUseRRT(useRRT)
	moveTo.AvoidBall(avoidBall)
	moveTo.AvoidGoallines(!m.allowGoalArea)
	moveTo.AllowOutsideField(m.allowOutsideField)
	moveTo.AllowBehindGoalLine(m.allowBehindGoal)

	act := moveTo.GetMoveToAction(gi)
	act.Dest = avoidRobotsOnApproach(m.team, m.id, myPos, act.Dest, gi)
	act.Dribble = false
	act.KickSpeed = 0

	if m.ballRolling(gi) {
		act.Dest.Angle = myPos.AngleToPosition(ballPos)
	} else if !m.readyToFaceKick(myPos, ballPos, behindTarget) {
		act.Dest.Angle = limitedOrientationStep(myPos.Angle, kickAngle, maxTargetOrientationStep)
	} else {
		act.Dest.Angle = kickAngle
	}

	captureReady := capturePoseReady(myPos, ballPos, m.to, headingErr)
	ballCentered := m.contactPointCentered(robot, ballPos)
	printCaptureDebug(
		m.debugLabel("far"),
		m.team,
		m.id,
		robot,
		myPos,
		ballPos,
		m.to,
		act.Dest,
		headingErr,
		captureReady,
		ballCentered,
		false,
		0,
		math.NaN(),
	)
	return act
}

func (m *KickBall) nearBallAction(
	gi *info.GameInfo,
	robot *info.Robot,
	myPos, ballPos info.Position,
	kickAngle, headingErr float64,
) action.Action {
	dist := myPos.Dist2d(ballPos)
	along, sideErr, lineOK := lineErrorToTarget(myPos, ballPos, m.to)
	onLine := lineOK && m.onKickLine(gi, robot, ballPos, along, sideErr, headingErr)
	forward, lateral, offsetOK := robot.BallLocalOffset(ballPos)
	ballCentered := offsetOK && math.Abs(lateral) < info.KickCenterTolerance
	captureReady := capturePoseReady(myPos, ballPos, m.to, headingErr)

	if !m.alignOnly {
		striking, armed := m.updateStrike(gi, ballPos, dist, onLine, forward, lateral, offsetOK)
		if striking {
			return m.strikeAction(robot, myPos, ballPos, along, kickAngle, headingErr, captureReady, ballCentered, armed)
		}
	}

	keepWide := !behindBallHalfPlane(ballPos, myPos, m.to) || !ballCentered
	minMargin := captureOrbitMargin(headingErr, onLine, keepWide)

	lineup := behindBallDest(ballPos, m.to, minMargin)
	carrot := aroundBallDest(ballPos, myPos, lineup, minMargin)
	carrot = avoidRobotsOnApproach(m.team, m.id, myPos, carrot, gi)
	carrot.Angle = steppedOrientation(myPos, ballPos, kickAngle)

	printCaptureDebug(
		m.debugLabel("align"),
		m.team,
		m.id,
		robot,
		myPos,
		ballPos,
		m.to,
		carrot,
		headingErr,
		captureReady,
		ballCentered,
		false,
		0,
		minMargin,
	)

	return &action.MoveTo{
		Id:                  int(m.id),
		Team:                m.team,
		Pos:                 myPos,
		Dest:                carrot,
		AllowOutsideField:   m.allowOutsideField,
		AllowBehindGoalLine: m.allowBehindGoal,
		AllowGoalArea:       m.allowGoalArea,
		MinLinearSpeed:      aroundBallLinearSpeed(myPos, carrot, ballPos, m.to),
		Dribble:             false,
	}
}

func (m *KickBall) updateStrike(
	gi *info.GameInfo,
	ballPos info.Position,
	dist float64,
	onLine bool,
	forward, lateral float64,
	offsetOK bool,
) (striking bool, armed bool) {
	trusted := m.ballTrusted(gi)

	m.stateMu.Lock()
	defer m.stateMu.Unlock()

	if !m.striking {
		if trusted &&
			!m.ballMoving(gi) &&
			onLine &&
			dist <= kickStrikeEnterDist &&
			offsetOK &&
			forward > 0 &&
			math.Abs(lateral) <= alignTransitionLateralTolerance {
			m.striking = true
			m.confirmFrames = 0
		}
	} else {
		if !trusted ||
			!onLine ||
			dist > kickStrikeExitDist ||
			!offsetOK ||
			forward <= 0 ||
			math.Abs(lateral) > kickStrikeExitLateralTolerance {
			m.striking = false
			m.confirmFrames = 0
		}
	}

	if !m.striking {
		return false, false
	}

	m.confirmFrames++
	armed = m.confirmFrames >= kickArmConfirmFrames
	if armed && !m.hasArmed {
		m.hasArmed = true
		m.kickOrigin = ballPos
	}
	return true, armed
}

func (m *KickBall) strikeAction(
	robot *info.Robot,
	myPos, ballPos info.Position,
	along, kickAngle, headingErr float64,
	captureReady, ballCentered, armed bool,
) action.Action {
	ballV2 := info.Vec2{X: ballPos.X, Y: ballPos.Y}
	dir := info.Sub(info.Vec2{X: m.to.X, Y: m.to.Y}, ballV2)
	dir.DivNorm()

	// Aim a short step ahead on the kick line so any remaining side error is
	// pulled onto the line before contact, up to kickDriveThrough past the ball.
	railAlong := math.Min(along+kickRailLookahead, kickDriveThrough)
	destXY := info.Add(ballV2, dir.Mult(railAlong))
	dest := info.Position{X: destXY.X, Y: destXY.Y, Angle: kickAngle}

	var kickSpeed, kickAngleCmd float32
	if armed {
		kickSpeed = m.kickSpeed
		kickAngleCmd = m.kickAngle
	}

	printCaptureDebug(
		m.debugLabel("strike"),
		m.team,
		m.id,
		robot,
		myPos,
		ballPos,
		m.to,
		dest,
		headingErr,
		captureReady,
		ballCentered,
		false,
		kickSpeed,
		railAlong,
	)

	return &action.MoveTo{
		Id:                  int(m.id),
		Team:                m.team,
		Pos:                 myPos,
		Dest:                dest,
		AllowGoalArea:       m.allowGoalArea,
		AllowOutsideField:   m.allowOutsideField,
		AllowBehindGoalLine: m.allowBehindGoal,
		MinLinearSpeed:      aroundBallLinearSpeed(myPos, dest, ballPos, m.to),
		Dribble:             false,
		KickSpeed:           kickSpeed,
		KickAngle:           kickAngleCmd,
	}
}

func (m *KickBall) holdAction(myPos info.Position, angle float64) action.Action {
	dest := myPos
	dest.Angle = angle
	return &action.MoveTo{
		Id:                  int(m.id),
		Team:                m.team,
		Pos:                 myPos,
		Dest:                dest,
		AllowGoalArea:       m.allowGoalArea,
		AllowOutsideField:   m.allowOutsideField,
		AllowBehindGoalLine: m.allowBehindGoal,
		Dribble:             false,
	}
}

func (m *KickBall) resetStrike() {
	m.stateMu.Lock()
	m.striking = false
	m.confirmFrames = 0
	m.stateMu.Unlock()
}

func (m *KickBall) debugLabel(phase string) string {
	if m.alignOnly {
		return "align-" + phase
	}
	return "kick-" + phase
}

func (m *KickBall) behindPoint(ballPos info.Position, clearance float64) info.Position {
	ballV2 := info.Vec2{X: ballPos.X, Y: ballPos.Y}
	dir := info.Sub(info.Vec2{X: m.to.X, Y: m.to.Y}, ballV2)
	if dir.Norm() < 1 {
		return ballPos
	}
	dir.DivNorm()
	robotXY := info.Sub(ballV2, dir.Mult(clearance))
	return info.Position{X: robotXY.X, Y: robotXY.Y, Angle: dir.Angle()}
}

func (m *KickBall) nearBall(myPos, ballPos info.Position, gi *info.GameInfo) bool {
	enterDist := kickFarApproachDist
	if m.ballRolling(gi) {
		enterDist = nearBallOrbitRetainDist
	}
	return m.latch.orbitBall(myPos.Dist2d(ballPos), enterDist, gi.Now())
}

func (m *KickBall) ballPos(gi *info.GameInfo) info.Position {
	ballPos, _ := gi.State.GetBall().GetEstimatedPosition()
	if m.ballRolling(gi) {
		m.latch.releaseBall()
		return ballPos
	}
	return m.latch.holdBall(ballPos, gi.Now())
}

func (m *KickBall) ballMoving(gi *info.GameInfo) bool {
	vel, ok := gi.State.GetTrackedBall().GetFreshTrackedVelocity(gi.Now(), alignTrackedBallMaxAge)
	return ok && vel.Norm2d() > alignRollingEnterSpeed
}

func (m *KickBall) ballRolling(gi *info.GameInfo) bool {
	now := gi.Now()
	ballVel, ok := gi.State.GetTrackedBall().GetFreshTrackedVelocity(now, alignTrackedBallMaxAge)
	return m.latch.ballRolling(ballVel.Norm2d(), ok, now)
}

func (m *KickBall) ballTrusted(gi *info.GameInfo) bool {
	kind, holder := gi.State.GetBall().GetEstimateKind()
	switch kind {
	case info.BallObserved:
		return true
	case info.BallInDribbler:
		return holder == gi.State.GetTeam(m.team)[m.id]
	default:
		return false
	}
}

func (m *KickBall) onKickLine(
	gi *info.GameInfo,
	robot *info.Robot,
	ballPos info.Position,
	along, sideErr, headingErr float64,
) bool {
	now := gi.Now()
	vel, fresh := gi.State.GetTrackedRobot(m.team, uint32(m.id)).GetFreshTrackedVelocity(now, alignTrackedBallMaxAge)
	if !fresh {
		vel = robot.GetVelocity()
	}
	sideSpeed := sideSpeedToLine(vel, ballPos, m.to)
	return m.latch.onKickLine(along, sideErr, sideSpeed, headingErr, now)
}

func (m *KickBall) readyToFaceKick(myPos, ballPos, behindTarget info.Position) bool {
	isBehind, onPassLine := m.passLineChecks(myPos, ballPos)
	return isBehind && (onPassLine || myPos.Dist2d(behindTarget) < kickTurnToTargetDist)
}

func (m *KickBall) passLineChecks(myPos, ballPos info.Position) (bool, bool) {
	along, sideErr, ok := lineErrorToTarget(myPos, ballPos, m.to)
	if !ok {
		return false, false
	}
	return along < -kickMinBehindBall, sideErr < captureLineTolerance
}

func (m *KickBall) contactPointCentered(robot *info.Robot, ballPos info.Position) bool {
	_, lateral, ok := robot.BallLocalOffset(ballPos)
	return ok && math.Abs(lateral) < info.KickCenterTolerance
}
