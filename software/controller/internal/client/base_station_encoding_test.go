package client

import (
	"encoding/binary"
	"testing"

	"github.com/LiU-SeeGoals/controller/internal/action"
	"github.com/LiU-SeeGoals/controller/internal/info"
	"github.com/LiU-SeeGoals/proto_go/robot_action"
)

func firmwareKickFields(t *testing.T, cmd BaseStationCommand) (speedCmPerSec int16, chip, queue bool) {
	t.Helper()
	buf, err := cmd.Encode()
	if err != nil {
		t.Fatal(err)
	}
	field := int16(binary.LittleEndian.Uint16(buf[offsetKickSpeed:]))
	return field & 0x03FF, field&(1<<10) != 0, field&(1<<11) != 0
}

func commandFor(t *testing.T, a action.Action) BaseStationCommand {
	t.Helper()
	cmd, ok := BaseStationCommandFor(a)
	if !ok {
		t.Fatalf("no base station command for %T", a)
	}
	return cmd
}

func TestKickCommandsQueueIRKick(t *testing.T) {
	tests := []struct {
		name      string
		action    action.Action
		wantSpeed int16
		wantChip  bool
	}{
		{"armed move to", &action.MoveTo{Id: 1, KickSpeed: 4}, 400, false},
		{"chip", &action.MoveTo{Id: 1, KickSpeed: 3, KickAngle: 45}, 300, true},
		{"standalone kick", &action.Kick{Id: 2, KickSpeed: 2}, 200, false},
		{"speed clamped to ten bits", &action.MoveTo{Id: 1, KickSpeed: 20}, 0x03FF, false},
	}
	for _, tt := range tests {
		t.Run(tt.name, func(t *testing.T) {
			cmd := commandFor(t, tt.action)
			if cmd.Kind != robot_action.ActionType_KICK_ACTION {
				t.Fatalf("kind = %v, want KICK_ACTION", cmd.Kind)
			}
			speed, chip, queue := firmwareKickFields(t, cmd)
			if speed != tt.wantSpeed || chip != tt.wantChip || !queue {
				t.Fatalf("speed=%d chip=%t queue=%t, want speed=%d chip=%t queue=true", speed, chip, queue, tt.wantSpeed, tt.wantChip)
			}
		})
	}
}

func TestMoveToWithoutKickStaysMoveTo(t *testing.T) {
	cmd := commandFor(t, &action.MoveTo{Id: 1, Dribble: true})
	if cmd.Kind != robot_action.ActionType_MOVE_TO_ACTION || cmd.KickSpeed != 0 || cmd.Aux != 1 {
		t.Fatalf("got %+v, want dribbling MOVE_TO without kick", cmd)
	}
}

func requireCancelAt(t *testing.T, got, pose BaseStationCommand) {
	t.Helper()
	if got.Kind != robot_action.ActionType_KICK_ACTION {
		t.Fatalf("kind = %v, want KICK_ACTION cancel", got.Kind)
	}
	if _, _, queue := firmwareKickFields(t, got); queue {
		t.Fatalf("cancel has the IR kick bit set: %+v", got)
	}
	if got.RobotID != pose.RobotID || got.PosX != pose.PosX || got.PosY != pose.PosY || got.PosW != pose.PosW ||
		got.DestX != pose.DestX || got.DestY != pose.DestY || got.DestW != pose.DestW || got.MaxSpeed != pose.MaxSpeed {
		t.Fatalf("cancel %+v does not keep the pose of %+v", got, pose)
	}
}

func TestQueuedKickIsCancelledByNextMoveTos(t *testing.T) {
	var k kickCanceller
	armed := commandFor(t, &action.MoveTo{
		Id:        3,
		Pos:       info.Position{X: 100, Y: -200, Angle: 0.5},
		Dest:      info.Position{X: 400, Y: -200, Angle: 0.5},
		KickSpeed: 4,
	})
	if out := k.outgoing(armed); len(out) != 1 || out[0] != armed {
		t.Fatalf("armed kick changed: %+v", out)
	}

	move := commandFor(t, &action.MoveTo{
		Id:             3,
		Pos:            info.Position{X: 120, Y: -190, Angle: 0.4},
		Dest:           info.Position{X: 900, Y: 300, Angle: 1.2},
		Dribble:        true,
		MaxLinearSpeed: 1.5,
	})
	for i := 0; i < kickCancelRepeats; i++ {
		out := k.outgoing(move)
		if len(out) != 1 {
			t.Fatalf("move %d: got %d commands, want 1", i, len(out))
		}
		requireCancelAt(t, out[0], move)
	}
	if out := k.outgoing(move); len(out) != 1 || out[0] != move {
		t.Fatalf("move after cancels: got %+v, want the move unchanged", out)
	}
}

func TestStopAfterQueuedKickCancelsFirst(t *testing.T) {
	var k kickCanceller
	armed := commandFor(t, &action.MoveTo{
		Id:        5,
		Pos:       info.Position{X: -1500, Y: 800, Angle: -1},
		Dest:      info.Position{X: -1400, Y: 800, Angle: -1},
		KickSpeed: 6,
	})
	k.outgoing(armed)

	stop := commandFor(t, &action.Stop{Id: 5})
	for i := 0; i < kickCancelRepeats; i++ {
		out := k.outgoing(stop)
		if len(out) != 2 || out[1] != stop {
			t.Fatalf("stop %d: got %+v, want cancel then stop", i, out)
		}
		requireCancelAt(t, out[0], armed)
	}
	if out := k.outgoing(stop); len(out) != 1 || out[0] != stop {
		t.Fatalf("stop after cancels: got %+v, want the stop alone", out)
	}
}

func TestKickCancelsAreTrackedPerRobot(t *testing.T) {
	var k kickCanceller
	k.outgoing(commandFor(t, &action.Kick{Id: 1, KickSpeed: 2}))

	other := commandFor(t, &action.MoveTo{Id: 2, Dest: info.Position{X: 10}})
	if out := k.outgoing(other); len(out) != 1 || out[0] != other {
		t.Fatalf("robot 2 move changed: %+v", out)
	}

	velocity := BaseStationCommand{Kind: robot_action.ActionType_MOVE_ACTION, RobotID: 1, DirX: 1, KickSpeed: 3}
	if out := k.outgoing(velocity); len(out) != 1 || out[0] != velocity {
		t.Fatalf("velocity move changed: %+v", out)
	}

	move := commandFor(t, &action.MoveTo{Id: 1, Dest: info.Position{X: 10}})
	for i := 0; i < kickCancelRepeats; i++ {
		out := k.outgoing(move)
		if len(out) != 1 {
			t.Fatalf("move %d: got %d commands, want 1", i, len(out))
		}
		requireCancelAt(t, out[0], move)
	}
}

func TestRequeuedKickRestartsCancels(t *testing.T) {
	var k kickCanceller
	armed := commandFor(t, &action.MoveTo{Id: 4, KickSpeed: 3})
	move := commandFor(t, &action.MoveTo{Id: 4})

	k.outgoing(armed)
	k.outgoing(move)
	k.outgoing(armed)
	for i := 0; i < kickCancelRepeats; i++ {
		if out := k.outgoing(move); len(out) != 1 || out[0].Kind != robot_action.ActionType_KICK_ACTION {
			t.Fatalf("move %d after requeue: got %+v, want a cancel", i, out)
		}
	}
	if out := k.outgoing(move); out[0] != move {
		t.Fatalf("got %+v, want the move unchanged", out)
	}
}
