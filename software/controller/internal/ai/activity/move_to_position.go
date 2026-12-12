package activity

import (
	"fmt"
	"math"

	"github.com/LiU-SeeGoals/controller/internal/action"
	"github.com/LiU-SeeGoals/controller/internal/ai/pathplanner"
	"github.com/LiU-SeeGoals/controller/internal/info"
)

const RRT = true

// Hysteresis for the look-ahead destination so it does not jump every frame when
// the path wiggles slightly (reduces in-front / behind oscillation on the polyline).
const (
	stickyAdvanceMM   = 95.0  // robot this close to current carrot -> advance to new look-ahead
	stickyHysteresis  = 170.0 // keep previous carrot if new candidate is within this of it
	stickyMinPursueMM = 40.0  // if closer than this to carrot, do not keep stale; take fresh cand
)

// pathLookID is a cheap fingerprint to reset sticky look-ahead when the plan changes.
type pathLookID struct {
	n              int
	ax, ay, bx, by int64 // deci-mm of first/last vertex
}

func makePathLookID(p []info.Position) pathLookID {
	if len(p) == 0 {
		return pathLookID{}
	}
	a, b := p[0], p[len(p)-1]
	return pathLookID{
		n:  len(p),
		ax: int64(a.X * 10), ay: int64(a.Y * 10),
		bx: int64(b.X * 10), by: int64(b.Y * 10),
	}
}

// MoveToPositionWithCollisionAvoidance handles collision avoidance using RRT
type MoveToPosition struct {
	team              info.Team
	id                info.ID
	final_destination info.Position
	path              []info.Position
	rrtConfig         pathplanner.RRTConfig
	gi                *info.GameInfo
	avoidBall         bool
	avoidGoallines    bool
	dribble           bool
	allowOutsideField bool
	allowBehindGoal   bool
	lastPosition      info.Position // Last position to detect lack of movement
	stuckThreshold    int           // Number of cycles to consider robot as stuck
	useRRT            bool          // Flag to enable/disable RRT-based collision avoidance
	// Sticky look-ahead (avoids flicker from per-tick reprojection)
	stickyDest   info.Position
	stickySet    bool
	stickyPathID pathLookID
}

// NewMoveToPosition creates a new instance.
func NewMoveToPosition(team info.Team, id info.ID, dest info.Position) *MoveToPosition {
	rrtConfig := pathplanner.RRTConfig{
		Mode:               pathplanner.ModeAStar, // A* with RRT fallback; set ModeRRT to go back
		MaxIterations:      1000,
		StepSize:           50.0,
		GoalBias:           0.05,
		WaypointThreshold:  600.0,
		FieldWidth:         9000.0,
		FieldHeight:        6000.0,
		CompletionDistance: 50.0,
	}
	return &MoveToPosition{
		team:              team,
		id:                id,
		final_destination: dest,
		path:              []info.Position{},
		rrtConfig:         rrtConfig,
		useRRT:            true, // Enable RRT by default
		avoidBall:         true, // Enable ball avoidance by default
		avoidGoallines:    true, // Enable goal-line avoidance by default
	}
}

// ContinueFrom keeps the previous move's look-ahead hysteresis. The sticky
// carrot is tied to the path fingerprint, so a changed plan still resets it.
func (m *MoveToPosition) ContinueFrom(previous Activity) {
	prev, ok := previous.(*MoveToPosition)
	if !ok || prev == nil || prev == m || prev.team != m.team || prev.id != m.id {
		return
	}
	m.stickyDest, m.stickySet, m.stickyPathID = prev.stickyDest, prev.stickySet, prev.stickyPathID
}

// continueMove builds the inner MoveToPosition of a wrapping activity, keeping
// the state of the one it used last frame (prev may be nil).
func continueMove(prev *MoveToPosition, team info.Team, id info.ID, dest info.Position) *MoveToPosition {
	move := NewMoveToPosition(team, id, dest)
	if prev != nil {
		move.ContinueFrom(prev)
	}
	return move
}

func (m *MoveToPosition) SetUseRRT(use bool) {
	m.useRRT = use
}

func (m *MoveToPosition) AvoidBall(avoid bool) {
	m.avoidBall = avoid
}
func (m *MoveToPosition) AvoidGoallines(avoid bool) {
	m.avoidGoallines = avoid
}

func (m *MoveToPosition) SetDribble(dribble bool) {
	m.dribble = dribble
}

func (m *MoveToPosition) AllowOutsideField(allow bool) {
	m.allowOutsideField = allow
}

func (m *MoveToPosition) AllowBehindGoalLine(allow bool) {
	m.allowBehindGoal = allow
}

// GetAction returns an action for the robot with RRT-based collision avoidance
func (m *MoveToPosition) GetAction(gi *info.GameInfo) action.Action {
	moveToAction := m.GetMoveToAction(gi)
	m.gi = gi
	return moveToAction
}

func (m *MoveToPosition) GetMoveToAction(gi *info.GameInfo) *action.MoveTo {
	myRobot := gi.State.GetTeam(m.team)[m.id]
	myPos, _ := myRobot.GetPosition()
	finalDestination := m.clampedFinalDestination(gi, myPos)

	if m.closeEnoughToGoal(gi) {
		// Arrived: drop the stored path so the next move plans from scratch.
		if ps := getPathService(m.team); ps != nil {
			ps.Clear(m.id)
		}
		m.path = nil
		act := &action.MoveTo{}
		act.Id = int(m.id)
		act.Team = m.team
		act.Pos = myPos
		act.Dest = finalDestination
		act.AllowOutsideField = m.allowOutsideField
		act.AllowBehindGoalLine = m.allowBehindGoal
		act.AllowGoalArea = !m.avoidGoallines
		act.Dribble = false
		return act
	}

	var targetPos info.Position

	if m.useRRT {
		targetPos = myPos

		ps := getPathService(m.team)
		if ps != nil {
			// Scale the step with the remaining distance on a local copy; mutating
			// m.rrtConfig would ratchet StepSize down for the activity's lifetime.
			cfg := m.fieldAwareRRTConfig(gi)
			cfg.StepSize = min(max(myPos.Dist2d(finalDestination)/100, 1), cfg.StepSize)
			m.path = ps.PlanPath(m.team, m.id, finalDestination, m.avoidBall, m.avoidGoallines, gi, cfg)
		} else {
			m.path = []info.Position{finalDestination}
		}
		m.path = clampPathToField(m.path, gi, m.fieldClampMargin(gi))

		obstacles := pathplanner.ObstaclesForRobot(m.team, m.id, m.avoidBall, m.avoidGoallines, gi)
		if len(m.path) > 0 {
			cand := m.pickLookAheadTarget(myPos, obstacles)
			targetPos = m.applyStickyLookAhead(myPos, cand)
		}
	} else {
		targetPos = finalDestination
	}
	targetPos = clampToField(targetPos, gi, m.fieldClampMargin(gi))

	act := &action.MoveTo{}
	act.Id = int(m.id)
	act.Team = m.team
	act.Pos = myPos
	act.Dest = targetPos
	act.Dest.Angle = finalDestination.Angle
	act.AllowOutsideField = m.allowOutsideField
	act.AllowBehindGoalLine = m.allowBehindGoal
	act.AllowGoalArea = !m.avoidGoallines
	act.Dribble = m.dribble
	// Include the full planned path for visualization in the GameViewer.
	// Note: this is a copy so UI serialization can't race on m.path.
	if len(m.path) > 0 {
		act.Path = pathFromRobotProjection(myPos, m.path)
	}
	return act
}

func (m *MoveToPosition) closeEnoughToGoal(gi *info.GameInfo) bool {
	currPos, _ := gi.State.GetTeam(m.team)[m.id].GetPosition()
	return pathplanner.DistanceBetween(currPos, m.clampedFinalDestination(gi, currPos)) <= m.rrtConfig.CompletionDistance
}

func (m *MoveToPosition) fieldAwareRRTConfig(gi *info.GameInfo) pathplanner.RRTConfig {
	cfg := m.rrtConfig
	if gi == nil || !gi.HasField() {
		return cfg
	}

	field := gi.FieldSize()
	if field.X > 0 {
		cfg.FieldWidth = field.X + 2*m.fieldExpansion(gi)
	}
	if field.Y > 0 {
		cfg.FieldHeight = field.Y + 2*m.fieldExpansion(gi)
	}
	return cfg
}

func (m *MoveToPosition) clampedFinalDestination(gi *info.GameInfo, myPos info.Position) info.Position {
	destination := clampToField(m.final_destination, gi, m.fieldClampMargin(gi))
	destination = pathplanner.ClampBallKeepoutDestination(m.team, myPos, destination, gi)
	return clampToField(destination, gi, m.fieldClampMargin(gi))
}

func (m *MoveToPosition) fieldExpansion(gi *info.GameInfo) float64 {
	if !m.allowOutsideField || gi == nil {
		return 0
	}
	return gi.FieldBoundaryWidth()
}

func (m *MoveToPosition) fieldClampMargin(gi *info.GameInfo) float64 {
	return -m.fieldExpansion(gi)
}

func clampToField(pos info.Position, gi *info.GameInfo, margin float64) info.Position {
	if gi == nil {
		return pos
	}
	return gi.ClampToField(pos, margin)
}

func clampPathToField(path []info.Position, gi *info.GameInfo, margin float64) []info.Position {
	if len(path) == 0 || gi == nil || !gi.HasField() {
		return path
	}

	clamped := make([]info.Position, len(path))
	for i, pos := range path {
		clamped[i] = gi.ClampToField(pos, margin)
	}
	return clamped
}

// Achieved reports whether the robot is close enough to the final destination.
// It has no side effects; GetAction clears the stored path on arrival.
func (m *MoveToPosition) Achieved(gi *info.GameInfo) bool {
	return m.closeEnoughToGoal(gi)
}

func (m *MoveToPosition) String() string {
	if m == nil {
		return "MoveToPosition: <nil>"
	}
	if m.gi == nil {
		return fmt.Sprintf("MoveToPosition: dest%v", m.final_destination)
	}
	currPos, _ := m.gi.State.GetTeam(m.team)[m.id].GetPosition()
	return fmt.Sprintf("MoveToPosition: dist%f", pathplanner.DistanceBetween(currPos, m.final_destination))
}

func (m *MoveToPosition) GetID() info.ID {
	return m.id
}

// pickLookAheadTarget uses arc-length along the path (forward from the robot’s projection)
// instead of a ring offset from the polyline, which used to pick points that could sit
// “behind” the robot on another segment and oscillate. Near the goal, snap to the last vertex
// when already inside the waypoint band and the segment is free.
func (m *MoveToPosition) pickLookAheadTarget(myPos info.Position, obstacles []pathplanner.Obstacle) info.Position {
	path := m.path
	last := path[len(path)-1]
	if pathplanner.DistanceBetween(myPos, last) < m.rrtConfig.WaypointThreshold &&
		pathplanner.IsPathClear(myPos, last, obstacles, pathplanner.PathClearanceMargin) {
		out := last
		out.Z = myPos.Z
		out.Angle = myPos.Angle
		return out
	}
	cand, ok := lookAheadAlongPathArclength(myPos, path, m.rrtConfig.WaypointThreshold)
	if !ok {
		cand = last
	}
	cand.Z = myPos.Z
	cand.Angle = myPos.Angle
	return cand
}

func (m *MoveToPosition) applyStickyLookAhead(myPos, cand info.Position) info.Position {
	id := makePathLookID(m.path)
	if !m.stickySet || m.stickyPathID != id {
		m.stickyDest = cand
		m.stickySet = true
		m.stickyPathID = id
		return cand
	}
	dRob := pathplanner.DistanceBetween(myPos, m.stickyDest)
	dCand := pathplanner.DistanceBetween(cand, m.stickyDest)
	if dRob < stickyAdvanceMM {
		m.stickyDest = cand
		return cand
	}
	if dCand < stickyHysteresis && dRob > stickyMinPursueMM {
		return m.stickyDest
	}
	m.stickyDest = cand
	return cand
}

func pathVertexCumulative(path []info.Position) []float64 {
	c := make([]float64, len(path))
	for i := 1; i < len(path); i++ {
		c[i] = c[i-1] + pathplanner.DistanceBetween(path[i-1], path[i])
	}
	return c
}

// projectRobotArcLength returns arc length from path[0] along the polyline to the foot of
// the perpendicular from the robot. Ties in distance prefer the foot farther along the path
// (avoids choosing a segment behind the robot when two are almost equidistant).
func projectRobotArcLength(robot info.Position, path []info.Position, cum []float64) (float64, bool) {
	if len(path) < 2 {
		return 0, len(path) == 1
	}
	r := robot.ToV2()
	bestD := math.MaxFloat64
	bestArc := -1.0
	for i := 0; i < len(path)-1; i++ {
		a := path[i].ToV2()
		b := path[i+1].ToV2()
		ab := info.Sub(b, a)
		ac := info.Sub(r, a)
		denom := info.DotV2(ab, ab)
		t := 0.0
		if denom > 1e-12 {
			t = info.DotV2(ac, ab) / denom
			if t < 0 {
				t = 0
			} else if t > 1 {
				t = 1
			}
		}
		foot := info.Add(a, ab.Mult(t))
		d := info.DistV2(foot, r)
		segLen := math.Sqrt(denom)
		arc := cum[i] + t*segLen
		if d < bestD-1e-4 {
			bestD, bestArc = d, arc
		} else if math.Abs(d-bestD) < 1e-4 && arc > bestArc {
			bestArc = arc
		}
	}
	if bestArc < 0 {
		return 0, false
	}
	return bestArc, true
}

func pointAtArclength(path []info.Position, cum []float64, s float64) info.Position {
	n := len(path)
	if n == 0 {
		return info.Position{}
	}
	if n == 1 || s <= cum[0] {
		return path[0]
	}
	if s >= cum[n-1] {
		return path[n-1]
	}
	for i := 0; i < n-1; i++ {
		if s < cum[i]-1e-6 {
			continue
		}
		if s <= cum[i+1]+1e-6 {
			seg := cum[i+1] - cum[i]
			if seg < 1e-9 {
				return path[i+1]
			}
			t := (s - cum[i]) / seg
			return info.Position{
				X: path[i].X + t*(path[i+1].X-path[i].X),
				Y: path[i].Y + t*(path[i+1].Y-path[i].Y),
				Z: 0,
			}
		}
	}
	return path[n-1]
}

func pathFromRobotProjection(robot info.Position, path []info.Position) []info.Position {
	if len(path) == 0 {
		return nil
	}
	if len(path) == 1 {
		return append([]info.Position(nil), path...)
	}
	cum := pathVertexCumulative(path)
	arc, ok := projectRobotArcLength(robot, path, cum)
	if !ok {
		return append([]info.Position(nil), path...)
	}
	out := make([]info.Position, 0, len(path))
	for i := 1; i < len(path); i++ {
		if cum[i] > arc+1e-6 {
			out = append(out, path[i])
		}
	}
	if len(out) == 0 {
		out = append(out, path[len(path)-1])
	}
	return out
}

// lookAheadAlongPathArclength walks forward by lookMm from the robot’s projection on the path.
func lookAheadAlongPathArclength(robot info.Position, path []info.Position, lookMm float64) (info.Position, bool) {
	if len(path) == 0 {
		return info.Position{}, false
	}
	if len(path) == 1 {
		return path[0], true
	}
	cum := pathVertexCumulative(path)
	total := cum[len(cum)-1]
	arc, ok := projectRobotArcLength(robot, path, cum)
	if !ok {
		return info.Position{}, false
	}
	s := math.Min(arc+lookMm, total)
	p := pointAtArclength(path, cum, s)
	return p, true
}
