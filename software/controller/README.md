![Team logo](./images/logo.png)

# See Goals Robot Controller

## Overview
### What is the purpose of this repo?
This is the repo containing the planing and exciton if a football game. All the strategies on how the robots will move and respond to opponents actions. This repo also is responsible for the connections with the SSL vision and the referee and sending the action to our robots.  

## Setup 🚀

Go to `https://github.com/LiU-SeeGoals/seegoals` and follow the setup in the README.md for running the code in docker containers.

After following the guide you should have a shell open in a container in the  `controller` repo (this repo) running locally. 

### running main script
To start the controller main program, go to 
```
cd cmd
```
And then run:
```
go run main.go
```

Now the main program have been started. 

### Logging

ATTENTION: If you cant view the logs because of permission issues, its because docker created them as root. You can fix this by running:
```
sudo chown -R $USER logs
```

This project uses the [zap logger](https://pkg.go.dev/go.uber.org/zap), exposed as `logger.Logger` from `internal/logger`. Importing the package has no side effects: the logger discards everything until `cmd/main.go` calls `logger.Init(dir)`, so tests never create log files.

The logs are written to `SEEGOALS_LOG_DIR` (default `../logs`, relative to the working directory; in Docker that is `software/controller/logs`) as readable.log and structured.log. The readable.log file is a human readable log file and the structured.log file is a structured log file. The structured log file is used for log analysis and can be used to create dashboards etc. The readable log file is used for debugging and should be used when you want to see the logs in a human readable format. The log files are automatically rotated when they reach a certain size.

you can view this file by running:
```
tail -f logs/readable.log
```

If you want to view a specific log level you can run:
```
tail -f log | grep INFO
```

if you want to view two or more log levels you can run:
```
tail -f log | grep -E 'INFO|ERROR'
```

Or if you want to view everything related to a specific robot you can run:
```
tail -f log | grep 'Robot 1'
```

To log something you can use the logger like this:
```go
package main

import "github.com/LiU-SeeGoals/controller/internal/logger"

func main() {
    logger.Logger.Info("Hello world")
    logger.Logger.Errorf("robot %d lost", 3)
}
```




## Project Structure

Project structure is based on: https://github.com/golang-standards/project-layout
If you ever wonder where to put new files, please refer to it. 

This diagram describes how different part of the controller interacts with each other. It does not follow any specific diagram standard but is meant to give intuition on how the controller works. Each part in the diagram is described in more detail below.

![Team logo](./images/systemet.drawio.svg)

### Receiver
The Receiver in the diagram represent the SSLReceiver struct which is responsible for receiving packets from the SSL vision and referee systems and subscribing to its multicast address. The Receiver is indifferent to whether it's the real ssl system or the simulation. 

The packets received are serialized with protobuf and contains information about robot positions, ball position, field geometry etc. for e detailed list see [INSERT LINK TO PROTOBUF WIKI]. This information is not guaranteed to be correct, robots or the ball can be missing, this should be handled by the GameInfo which is source of truth for the gamestate.


### GameInfo
The GameInfo is a struct that contains the source of truth for the gamestate, referee status and the field geometry. This is the only place where the gamestate is updated and should be the only place where the gamestate is read from. The gamestate is updated by the GameInfo when new packets are received from the Receiver. 

### AI
Each team has an `ai.Ai` that runs one synchronous pipeline per control frame on the runner's goroutine: the planner (strategy, roles, referee handling) updates each robot's activity, then the activity executor turns the activities into actions, in robot ID order, and applies the referee and field safety limits. Nothing in the pipeline runs in the background.

AI code reads time through `gi.Now()` (an `info.Clock`, the wall clock by default) instead of `time.Now()`, so tests can control time with `info.ManualClock`.


### WebServer
Todo

### Client
Actions (`internal/action`) are plain commands with no wire format. The clients translate them: `BaseStationClient` encodes the 32-byte radio frame for the real robots (`base_station_encoding.go`), and `SimClient` runs `SimMotion`, a simulator-side stand-in for the robots' onboard position controller. Its limits are set with `SIM_MAX_LINEAR_MPS` (default 1.0), `SIM_MAX_ANGULAR_RADPS` (3.0) and `SIM_MAX_LINEAR_ACC_MPS2` (0 = no acceleration limit).

## Code standard
This project uses the [SeeGoals Go standard](https://github.com/LiU-SeeGoals/wiki/wiki/1.1.-Processes-&-Standards#seegoal---go-coding-standard).


## Compiling/Building

The project can be compiled by running `/scripts/build.sh`. This generates the executable in `/build` folder.

## Environment
The `config` package reads settings from environment variables. Every setting has a default matching the repository's `environment.ini`, so tests and local runs need no file. A `.env` file is optional: the controller loads the file named by `SEEGOALS_ENV_FILE`, or else the first `.env` in the working directory or one of its parents (docker-compose mounts `environment.ini` there). Variables already set in the environment win over the file.

Following are the most important environment variables:

* `ENVIRONMENT` - environment flag to indicate what setup is being used
* `SSL_VISION_MULTICAST_ADDR` - multicast IP used by SSL vision
* `SSL_VISION_MAIN_PORT` - port used for tracking, detection, and geometry packets
* `SIM_ADDR` - sim IP address
* `SIM_COMMAND_LISTEN_PORT` - sim command listen port
* `GC_PUBLISH_ADDR` - multicast IP used by game controller
* `GC_PUBLISH_PORT` - publish port used by game controller
* `WEB_VISION_UI_PORT` - port on host machine for SSL vision UI when running docker
* `WEB_GC_UI_PORT` - port on host machine for game controller UI when running docker

### Vision timing diagnosis

Start the controller process with `SEEGOALS_VISION_TIMING=1` in its environment
to print one timing sample per second for each raw camera and the tracked stream.
`age` is the time from the frame timestamp to controller receipt. For raw
frames, `processor` is `t_sent - t_capture`; `after-send` is the remaining time
up to controller receipt. The values print to tenths of a millisecond, so
`after-send=0.0ms` can mean a small nonzero delay. Tracked `age` is measured
when the control loop consumes the packet; it includes tracker processing and
any wait for a raw frame. These age values require synchronized host clocks.
The camera's own exposure, network, and decoder delay before OpenCV returns a
frame is not included in `processor` and needs a physical motion or flash test.

### Robot telemetry

Each robot answers every radio command with an 18-byte status in the nRF24 ACK.
The basestation forwards it as UDP multicast to
`AI_ACTIONS_BASESTATION_MULTICAST_ADDR:AI_ROBOT_TELEMETRY_MULTICAST_PORT`
(default `239.0.0.2:10000`). `BaseStationClient.Telemetry(robotID)` returns the
latest status for a robot. `IRKickOn` is true while a kick is queued to fire
when the ball breaks the IR beam, and `KickerReady()` is true while the
capacitors are charged (kicker charged or armed). Start the controller with
`SEEGOALS_ROBOT_TELEMETRY=1` to print one line per robot per second.

| Bytes | Field |
|-------|-------|
| 0 | Packet type (2) |
| 1 | Robot ID |
| 2 | Kicker state: 0 uninitialized, 1 idle, 2 charging, 3 charged, 4 armed, 5 kicking, 6 fault |
| 3 | Kick counter, increases each time a kick fires |
| 4 | Flags: bit 0 movement enabled, bit 1 IMU calibrated, bit 2 dribbler on, bit 3 IR kick on |
| 5-8 | Position x, y from the robot's state estimator (mm) |
| 9-10 | Angle (mrad) |
| 11-14 | Velocity x, y in the robot frame (mm/s) |
| 15-16 | Angular velocity from the gyro (mrad/s) |
| 17 | Last action type the robot received |

All multi-byte fields are little-endian signed 16-bit. Telemetry only flows
while the controller is sending commands, and each status is from the robot's
previous command.

The basestation writes a per-robot sequence number into byte 31 of every
command before transmitting it, so two consecutive packets to a robot are never
identical and the nRF24 duplicate filter never drops a command.

### Robot kicking

Bytes 2-3 of a kick command hold the ball speed in cm/s in bits 0-9 (at most
10.23 m/s), bit 10 to use the chipper and bit 11 to queue the kick. A queued
kick fires when the ball breaks the robot's IR beam, and the robot keeps it
queued until then or until a kick command with bit 11 clear cancels it. Every
kick the controller sends sets bit 11. After a robot gets one, its next three
MoveTo or Stop commands also cancel the queued kick, so it does not kick once
the AI stops asking for it: a MoveTo goes out as a cancel with the same target,
and a Stop goes out right after a cancel. The cancel is sent three times because
the radio does not resend lost packets.

<!-- ## Docker environment
The docker environment should be used for local development. It uses sim to simulate the game.

To start the environment:
```sh
./scripts/compose_up.sh
```

This will start the docker environment (in detached mode). The Seegoals controller is meant to be run from inside the container. The controller container can be entered by:
```sh
./scripts/enter.sh
```

Taking down the environment is done with
```sh
./scripts/compose_down.sh
``` -->
