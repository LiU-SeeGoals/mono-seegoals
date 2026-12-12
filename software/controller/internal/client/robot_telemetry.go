package client

import (
	"encoding/binary"
	"fmt"
	"net"
	"os"
	"sync"
	"time"

	"github.com/LiU-SeeGoals/controller/internal/config"
	"github.com/LiU-SeeGoals/proto_go/robot_action"
	"golang.org/x/net/ipv4"
)

const (
	robotTelemetryType = 2
	RobotTelemetrySize = 18

	telemetryFlagMovementEnabled = 0x01
	telemetryFlagImuCalibrated   = 0x02
	telemetryFlagDribblerOn      = 0x04
	telemetryFlagIRKickOn        = 0x08
)

var robotTelemetryPrintEnabled = os.Getenv("SEEGOALS_ROBOT_TELEMETRY") == "1"

type KickerState uint8

const (
	KickerUninitialized KickerState = iota
	KickerIdle
	KickerCharging
	KickerCharged
	KickerArmed
	KickerKicking
	KickerFault
)

func (s KickerState) String() string {
	switch s {
	case KickerUninitialized:
		return "uninitialized"
	case KickerIdle:
		return "idle"
	case KickerCharging:
		return "charging"
	case KickerCharged:
		return "charged"
	case KickerArmed:
		return "armed"
	case KickerKicking:
		return "kicking"
	case KickerFault:
		return "fault"
	default:
		return fmt.Sprintf("unknown(%d)", uint8(s))
	}
}

type RobotTelemetry struct {
	RobotID         int
	KickerState     KickerState
	KickCount       uint8
	MovementEnabled bool
	ImuCalibrated   bool
	DribblerOn      bool
	IRKickOn        bool
	PosX            float64
	PosY            float64
	Angle           float64
	LocalVelX       float64
	LocalVelY       float64
	AngularVel      float64
	LastAction      robot_action.ActionType
	ReceivedAt      time.Time
}

func (t RobotTelemetry) KickerReady() bool {
	return t.KickerState == KickerCharged || t.KickerState == KickerArmed
}

func DecodeRobotTelemetry(buf []byte) (RobotTelemetry, error) {
	if len(buf) < RobotTelemetrySize {
		return RobotTelemetry{}, fmt.Errorf("robot telemetry too short: %d bytes", len(buf))
	}
	if buf[0] != robotTelemetryType {
		return RobotTelemetry{}, fmt.Errorf("unknown robot telemetry type: %d", buf[0])
	}

	readInt16 := func(offset int) float64 {
		return float64(int16(binary.LittleEndian.Uint16(buf[offset:])))
	}
	flags := buf[4]

	return RobotTelemetry{
		RobotID:         int(buf[1]),
		KickerState:     KickerState(buf[2]),
		KickCount:       buf[3],
		MovementEnabled: flags&telemetryFlagMovementEnabled != 0,
		ImuCalibrated:   flags&telemetryFlagImuCalibrated != 0,
		DribblerOn:      flags&telemetryFlagDribblerOn != 0,
		IRKickOn:        flags&telemetryFlagIRKickOn != 0,
		PosX:            readInt16(5),
		PosY:            readInt16(7),
		Angle:           readInt16(9) / 1000,
		LocalVelX:       readInt16(11),
		LocalVelY:       readInt16(13),
		AngularVel:      readInt16(15) / 1000,
		LastAction:      robot_action.ActionType(buf[17]),
	}, nil
}

type RobotTelemetryClient struct {
	addr      *net.UDPAddr
	conn      *net.UDPConn
	mutex     sync.RWMutex
	latest    map[int]RobotTelemetry
	lastPrint map[int]time.Time
}

func NewRobotTelemetryClient(address string) (*RobotTelemetryClient, error) {
	addr, err := net.ResolveUDPAddr("udp", address)
	if err != nil {
		return nil, err
	}

	return &RobotTelemetryClient{
		addr:      addr,
		latest:    make(map[int]RobotTelemetry),
		lastPrint: make(map[int]time.Time),
	}, nil
}

func (c *RobotTelemetryClient) Connect() error {
	var iface *net.Interface
	if name := config.GetAIMulticastInterface(); name != "" {
		found, err := net.InterfaceByName(name)
		if err != nil {
			return err
		}
		iface = found
	}

	conn, err := net.ListenMulticastUDP("udp", iface, c.addr)
	if err != nil {
		return err
	}
	if iface == nil {
		joinOnAllInterfaces(conn, c.addr.IP)
	}
	c.conn = conn

	go c.receive()
	return nil
}

func joinOnAllInterfaces(conn *net.UDPConn, group net.IP) {
	ifaces, err := net.Interfaces()
	if err != nil {
		return
	}
	packetConn := ipv4.NewPacketConn(conn)
	for i := range ifaces {
		iface := &ifaces[i]
		if iface.Flags&net.FlagUp == 0 || iface.Flags&net.FlagMulticast == 0 {
			continue
		}
		_ = packetConn.JoinGroup(iface, &net.UDPAddr{IP: group})
	}
}

func (c *RobotTelemetryClient) Get(robotID int) (RobotTelemetry, bool) {
	c.mutex.RLock()
	defer c.mutex.RUnlock()
	telemetry, ok := c.latest[robotID]
	return telemetry, ok
}

func (c *RobotTelemetryClient) receive() {
	buf := make([]byte, 64)
	for {
		n, err := c.conn.Read(buf)
		if err != nil {
			fmt.Printf("Unable to receive robot telemetry: %v\n", err)
			continue
		}

		telemetry, err := DecodeRobotTelemetry(buf[:n])
		if err != nil {
			continue
		}
		telemetry.ReceivedAt = time.Now()

		c.mutex.Lock()
		c.latest[telemetry.RobotID] = telemetry
		c.mutex.Unlock()

		c.print(telemetry)
	}
}

func (c *RobotTelemetryClient) print(t RobotTelemetry) {
	if !robotTelemetryPrintEnabled || t.ReceivedAt.Sub(c.lastPrint[t.RobotID]) < time.Second {
		return
	}
	c.lastPrint[t.RobotID] = t.ReceivedAt

	fmt.Printf("[robot-telemetry] robot=%d kicker=%s ir_kick=%t kicks=%d pos=(%.0f, %.0f) angle=%.2f vel=(%.0f, %.0f) omega=%.2f moving=%t imu=%t dribbler=%t last=%s\n",
		t.RobotID, t.KickerState, t.IRKickOn, t.KickCount, t.PosX, t.PosY, t.Angle,
		t.LocalVelX, t.LocalVelY, t.AngularVel, t.MovementEnabled, t.ImuCalibrated, t.DribblerOn, t.LastAction)
}
