package client

import (
	"testing"

	"github.com/LiU-SeeGoals/proto_go/robot_action"
)

var firmwareTelemetryBytes = []byte{
	0x02, 0x03, 0x04, 0x07, 0x0d, 0x2e, 0xfb, 0xc4, 0x09,
	0xdd, 0xf9, 0x20, 0x03, 0x6a, 0xff, 0x46, 0x0c, 0x02,
}

func TestDecodeRobotTelemetryMatchesFirmwareEncoder(t *testing.T) {
	got, err := DecodeRobotTelemetry(firmwareTelemetryBytes)
	if err != nil {
		t.Fatal(err)
	}

	want := RobotTelemetry{
		RobotID:         3,
		KickerState:     KickerArmed,
		KickCount:       7,
		MovementEnabled: true,
		ImuCalibrated:   false,
		DribblerOn:      true,
		IRKickOn:        true,
		PosX:            -1234,
		PosY:            2500,
		Angle:           -1.571,
		LocalVelX:       800,
		LocalVelY:       -150,
		AngularVel:      3.142,
		LastAction:      robot_action.ActionType_MOVE_TO_ACTION,
	}
	if got != want {
		t.Fatalf("decoded %+v, want %+v", got, want)
	}
	if !got.KickerReady() {
		t.Fatal("an armed kicker is charged and must be ready")
	}
}

func TestKickerReadyOnlyWhenCharged(t *testing.T) {
	for state := KickerUninitialized; state <= KickerFault; state++ {
		want := state == KickerCharged || state == KickerArmed
		if got := (RobotTelemetry{KickerState: state}).KickerReady(); got != want {
			t.Errorf("KickerReady() in state %s = %t, want %t", state, got, want)
		}
	}
}

func TestDecodeRobotTelemetryRejectsBadPackets(t *testing.T) {
	if _, err := DecodeRobotTelemetry(firmwareTelemetryBytes[:RobotTelemetrySize-1]); err == nil {
		t.Fatal("short packet was accepted")
	}

	wrongType := append([]byte(nil), firmwareTelemetryBytes...)
	wrongType[0] = 0x57
	if _, err := DecodeRobotTelemetry(wrongType); err == nil {
		t.Fatal("packet with unknown type was accepted")
	}

	previousLayout := append([]byte(nil), firmwareTelemetryBytes...)
	previousLayout[0] = 0x01
	if _, err := DecodeRobotTelemetry(previousLayout); err == nil {
		t.Fatal("packet in the previous 20-byte layout was accepted")
	}
}

func TestDecodeRobotTelemetryAcceptsLongerPackets(t *testing.T) {
	longer := append(append([]byte(nil), firmwareTelemetryBytes...), 0xaa, 0xbb)
	got, err := DecodeRobotTelemetry(longer)
	if err != nil {
		t.Fatal(err)
	}
	if got.RobotID != 3 || got.KickCount != 7 {
		t.Fatalf("unexpected decode of longer packet: %+v", got)
	}
}
