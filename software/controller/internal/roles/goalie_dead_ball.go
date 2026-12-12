package roles

import (
	"math"
	"time"

	"github.com/LiU-SeeGoals/controller/internal/ai"
	"github.com/LiU-SeeGoals/controller/internal/ai/activity"
	"github.com/LiU-SeeGoals/controller/internal/frameworks/state_machine"
	"github.com/LiU-SeeGoals/controller/internal/info"
)

const (
	deadBallStillDuration     = 3 * time.Second
	deadBallMaxTrackedSpeed   = 0.04
	deadBallStillRadius       = 60.0
	deadBallGoalieMaxDistance = 1900.0
	goalieRescueControlRadius = 420.0

	goalieChipKickSpeed         = 3.0
	goalieSimChipAngleInDegrees = 45
)

type deadBallTracker struct {
	active bool
	since  time.Time
	anchor info.Position
}

type GoalieCollectDeadBallState struct {
	gi              *info.GameInfo
	robotId         info.ID
	team            info.Team
	name            state_machine.StateName
	activityHandler *ai.ActivityHandler
}

type GoalieSafeClearState struct {
	Name            state_machine.StateName
	RobotId         info.ID
	Team            info.Team
	KickAct         *activity.KickBall
	Gi              *info.GameInfo
	ActivityHandler *ai.ActivityHandler
	Ctx             *GoalieSafeClearIntent
}

type GoalieSafeClearIntent struct {
	gi       *info.GameInfo
	team     info.Team
	selfID   info.ID
	fallback info.Position
	target   info.Position
	frozen   bool
	found    bool
}

func (t *deadBallTracker) Observe(gi *info.GameInfo, team info.Team) {
	ballPos, err := gi.State.GetBall().GetEstimatedPosition()
	if err != nil || !goalieDeadBallBaseCandidate(gi, team, ballPos) {
		t.Reset()
		return
	}

	if t.active && t.anchor.Dist2d(ballPos) <= deadBallStillRadius {
		return
	}

	t.active = true
	t.since = gi.Now()
	t.anchor = ballPos
}

func (t *deadBallTracker) Reset() {
	t.active = false
	t.since = time.Time{}
	t.anchor = info.Position{}
}

func (t *deadBallTracker) StillLongEnough(now time.Time) bool {
	return t.active && now.Sub(t.since) >= deadBallStillDuration
}

func (gr *GoalieRole) ShouldCollectDeadBall() bool {
	if gr.HasBallControl(GoalieBallControlRadius) || !gr.deadBall.StillLongEnough(gr.gi.Now()) {
		return false
	}

	ballPos, err := gr.gi.State.GetBall().GetEstimatedPosition()
	if err != nil || !goalieDeadBallBaseCandidate(gr.gi, gr.team, ballPos) {
		return false
	}

	goaliePos, err := gr.gi.State.GetRobotPosition(gr.team, gr.id)
	if err != nil || goaliePos.Dist2d(ballPos) > deadBallGoalieMaxDistance {
		return false
	}

	return true
}

func (s *GoalieCollectDeadBallState) Initialize() {}

func (s *GoalieCollectDeadBallState) GetName() state_machine.StateName {
	return s.name
}

func (s *GoalieCollectDeadBallState) Update() state_machine.EventName {
	if goalieHasBallControl(s.gi, s.team, s.robotId, goalieRescueControlRadius) {
		return EventBallOwner
	}

	ballPos, err := s.gi.State.GetBall().GetEstimatedPosition()
	if err != nil || !goalieDeadBallBaseCandidate(s.gi, s.team, ballPos) {
		return EventBallLost
	}

	s.activityHandler.AddActivity(activity.NewGoalieCollectDeadBall(s.team, s.robotId))
	return state_machine.NoEvent
}

func (s *GoalieSafeClearState) Initialize() {
	s.KickAct = nil
	s.Ctx.FreezeTarget()
}

func (s *GoalieSafeClearState) GetName() state_machine.StateName {
	return s.Name
}

func (s *GoalieSafeClearState) Update() state_machine.EventName {
	if !goalieHasBallControl(s.Gi, s.Team, s.RobotId, goalieRescueControlRadius) {
		s.Ctx.ResetTarget()
		return EventBallLost
	}

	if !s.Ctx.HasSafeTarget() {
		s.KickAct = nil
		s.ActivityHandler.AddActivity(activity.NewGoalieCollectDeadBall(s.Team, s.RobotId))
		return state_machine.NoEvent
	}

	if s.KickAct == nil {
		s.KickAct = activity.NewKickBall(s.Team, s.RobotId, s.Ctx.GetTargetPosition())
		s.KickAct.SetDirect(true)
		s.KickAct.AllowGoalArea(true)
		s.KickAct.AllowOutsideField(true)
		s.KickAct.AllowBehindGoalLine(true)
		s.KickAct.SetKickSpeed(goalieChipKickSpeed)
		s.KickAct.SetKickAngle(goalieSimChipAngleInDegrees)
	}

	// Republish every frame, as KickState does.
	s.ActivityHandler.AddActivity(s.KickAct)
	if s.KickAct.Achieved(s.Gi) {
		s.Ctx.ResetTarget()
		return EventKicked
	}
	return state_machine.NoEvent
}

func (gc *GoalieSafeClearIntent) FreezeTarget() {
	if gc.frozen && gc.found {
		return
	}
	target, ok := chooseSimpleGoalieChipTarget(gc.gi, gc.team, gc.selfID)
	if !ok {
		gc.frozen = false
		gc.found = false
		return
	}
	gc.target = target
	gc.frozen = true
	gc.found = true
}

func (gc *GoalieSafeClearIntent) ResetTarget() {
	gc.frozen = false
	gc.found = false
	gc.target = info.Position{}
}

func (gc *GoalieSafeClearIntent) HasSafeTarget() bool {
	if gc.frozen && gc.found {
		return true
	}
	gc.FreezeTarget()
	return gc.found
}

func (gc *GoalieSafeClearIntent) GetTargetPosition() info.Position {
	if gc.HasSafeTarget() {
		return gc.target
	}
	return gc.fallback
}

func goalieDeadBallBaseCandidate(gi *info.GameInfo, team info.Team, ballPos info.Position) bool {
	if gi == nil || gi.State == nil || !gi.HasField() || !goalieRescueAllowedByRef(gi) {
		return false
	}
	if gi.State.GetBall().GetPossessor() != nil {
		return false
	}
	if !ballInOwnGoalArea(gi, team, ballPos) {
		return false
	}
	vel, ok := gi.State.GetTrackedBall().GetFreshTrackedVelocity(gi.Now(), 200*time.Millisecond)
	if !ok || vel.Norm2d() > deadBallMaxTrackedSpeed {
		return false
	}
	return true
}

func goalieRescueAllowedByRef(gi *info.GameInfo) bool {
	if gi.Status == nil || gi.Status.GetGameEvent() == nil {
		return true
	}
	ge := gi.Status.GetGameEvent()
	switch ge.CurrentState {
	case info.STATE_STOPPED, info.STATE_BALL_PLACEMENT, info.STATE_FREE_KICK,
		info.STATE_KICKOFF_PREPARATION, info.STATE_PENALTY_PREPARATION, info.STATE_TIMEOUT:
		return false
	case info.STATE_HALTED:
		return ge.RefCommand == info.UNINITIALIZED
	default:
		return true
	}
}

func goalieHasBallControl(gi *info.GameInfo, team info.Team, id info.ID, radius float64) bool {
	robotPos, err := gi.State.GetRobotPosition(team, id)
	if err != nil {
		return false
	}
	ballPos, err := gi.State.GetBall().GetEstimatedPosition()
	if err != nil {
		return false
	}
	return robotPos.Dist2d(ballPos) <= radius
}

func ballInOwnGoalArea(gi *info.GameInfo, team info.Team, ballPos info.Position) bool {
	zone, ok := ownGoalNoGoZone(gi, team)
	return ok && zone.contains(ballPos)
}

func ownGoalNoGoZone(gi *info.GameInfo, team info.Team) (interceptGoalNoGoZone, bool) {
	if defenseXSign(gi, team) > 0 {
		return interceptGoalNoGoZoneForSide(gi, true)
	}
	return interceptGoalNoGoZoneForSide(gi, false)
}

func chooseSimpleGoalieChipTarget(gi *info.GameInfo, team info.Team, selfID info.ID) (info.Position, bool) {
	if gi == nil || gi.State == nil || !gi.HasField() {
		return info.Position{}, false
	}

	ballPos, _ := gi.State.GetBall().GetEstimatedPosition()
	field := gi.FieldSize()
	halfX := field.X / 2
	halfY := field.Y / 2
	if halfX <= 0 {
		halfX = 4500
	}
	if halfY <= 0 {
		halfY = 3000
	}

	xSign := defenseXSign(gi, team)
	fieldMargin := 500.0
	target := info.Position{
		X: -xSign * halfX * 0.25,
		Y: math.Max(-halfY+fieldMargin, math.Min(halfY-fieldMargin, ballPos.Y)),
		Z: 0,
	}
	_ = selfID
	return target, true
}
