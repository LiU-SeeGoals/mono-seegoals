package plan

import (
	"github.com/LiU-SeeGoals/controller/internal/ai"
	"github.com/LiU-SeeGoals/controller/internal/ai/activity"
	"github.com/LiU-SeeGoals/controller/internal/debugstate"
	"github.com/LiU-SeeGoals/controller/internal/info"
)

type dismissedState struct {
	side     float64
	activity *activity.MoveToPosition
}

type combinedDismissalManager struct {
	activityHandler *ai.ActivityHandler
	gi              *info.GameInfo
	team            info.Team
	dismissedRobots []info.ID
	dismissedStates map[info.ID]*dismissedState
}

func newCombinedDismissalManager(activityHandler *ai.ActivityHandler, gi *info.GameInfo, team info.Team) *combinedDismissalManager {
	return &combinedDismissalManager{
		activityHandler: activityHandler,
		gi:              gi,
		team:            team,
		dismissedRobots: []info.ID{},
		dismissedStates: make(map[info.ID]*dismissedState),
	}
}

func (dm *combinedDismissalManager) splitDismissedFromFieldRobots(fieldRobots []info.ID) []info.ID {
	// Prune inactive robots
	for _, dismissedID := range dm.dismissedRobots {
		if !containsRobot(fieldRobots, dismissedID) {
			dm.dismissedRobots = withoutRobot(dm.dismissedRobots, dismissedID)
		}
	}

	fieldRobots = dm.removeDismissed(fieldRobots)

	if dm.gi != nil && dm.gi.Status != nil {
		teamInfo := dm.gi.Status.GetTeamInfo(dm.team == info.Yellow)
		if teamInfo != nil && teamInfo.MaxAllowedBots != 0 {
			ballPos, _ := dm.gi.State.GetBall().GetEstimatedPosition()
			allowedFieldRobots := int(teamInfo.MaxAllowedBots) - 1

			// Dismiss additional robots if too many on field
			for len(fieldRobots) > allowedFieldRobots {
				id := dm.getRobotFarthestToPosition(fieldRobots, ballPos)
				dm.dismissedRobots = append(dm.dismissedRobots, id)
				fieldRobots = withoutRobot(fieldRobots, id)
			}
			// Release robots if too few on field
			for len(fieldRobots) < allowedFieldRobots && len(dm.dismissedRobots) > 0 {
				id := dm.dismissedRobots[0]
				dm.dismissedRobots = withoutRobot(dm.dismissedRobots, id)
				fieldRobots = append(fieldRobots, id)
			}
		}
	}

	return fieldRobots
}

func (dm *combinedDismissalManager) removeDismissed(activeRobots []info.ID) []info.ID {
	for _, dismissedID := range dm.dismissedRobots {
		activeRobots = withoutRobot(activeRobots, dismissedID)
	}

	return activeRobots
}

func (dm *combinedDismissalManager) updateDismissedStates() {
	// If dismissedID in dismissedRobots but not in dismissedStates, add it to dismissedStates
	for _, dismissedID := range dm.dismissedRobots {
		if _, found := dm.dismissedStates[dismissedID]; !found {
			dm.dismissedStates[dismissedID] = &dismissedState{side: dm.getClosestSide(dismissedID)}
		}
	}

	// If dismissedID in dismissedStates but not in dismissedRobots, remove it from dismissedStates
	for dismissedID := range dm.dismissedStates {
		if !containsRobot(dm.dismissedRobots, dismissedID) {
			delete(dm.dismissedStates, dismissedID)
			dm.activityHandler.ClearActivity(dismissedID)
		}
	}
}

func (dm *combinedDismissalManager) getClosestSide(dismissedID info.ID) float64 {
	side := 1.0

	pos, err := dm.gi.State.GetRobotPosition(dm.team, dismissedID)
	if err == nil {
		if pos.Y < 0 {
			side = -side
		}
	}

	return side
}

func (dm *combinedDismissalManager) updateDismissedActivities() {
	yPos := dm.gi.FieldSize().Y/2 + dm.gi.FieldBoundaryWidth()/2
	for _, dismissedID := range dm.dismissedRobots {
		state := dm.dismissedStates[dismissedID]

		if state.activity == nil {
			substitutionX := 0.0
			substitutionY := state.side * yPos
			target := info.Position{X: substitutionX, Y: substitutionY}
			newActivity := activity.NewMoveToPosition(dm.team, dismissedID, target)
			newActivity.AllowOutsideField(true)
			state.activity = newActivity
		}

		dm.activityHandler.AddActivity(state.activity)
		debugstate.SetRobotRole(dm.team, dismissedID, "Dismissed")
	}
}

func (dm *combinedDismissalManager) getRobotFarthestToPosition(fieldRobots []info.ID, target info.Position) info.ID {
	if len(fieldRobots) == 0 {
		return info.ID(0)
	}

	farthestID := fieldRobots[0]
	bestDist := 0.0

	for _, id := range fieldRobots {
		robotPos, err := dm.gi.State.GetRobotPosition(dm.team, id)
		if err != nil {
			continue
		}

		dist := robotPos.Dist2d(target)
		if dist > bestDist {
			bestDist = dist
			farthestID = id
		}
	}

	return farthestID
}
