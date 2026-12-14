package scripts
import (
	"time"
	"math"
	"fmt"
	"github.com/LiU-SeeGoals/controller/internal/ai/activity"
	"github.com/LiU-SeeGoals/controller/internal/info"
	"github.com/LiU-SeeGoals/controller/internal/scripting"
	"encoding/csv"
	"os"
	"strconv"
)
const(
	id_test = 2
	startSpeed = 0.5
	jump = 0.5
	endSpeed = 6
)
// UTför fuktionerna
func TestKick(s *scripting.Script){
	//justera startSpeed jump och endspeed så att man får för alla intervall man vill
	for speed := startSpeed;speed<=endSpeed; speed += jump {
		robo := info.ID(id_test)
		to_shoot := info.Position{X:7000,Y:0}
		getReadySim(s,robo)
		kicker_test(s,robo,float32(speed),to_shoot)
		start := time.Now()
		tim := time.Since(start)
		veloci := s.Get_vel()
		var speedList [][]string
		for tim<time.Second*10 && math.Hypot(veloci.X,veloci.Y) > 0.05{
			tim = time.Since(start)
			veloci = s.Get_vel()
			speedList = append(speedList,[]string{strconv.FormatFloat(tim.Seconds(),'f',3,64),strconv.FormatFloat(math.Hypot(veloci.X,veloci.Y),'f',3,64)})
			s.NextFrame()
			s.Wait(time.Millisecond*1)
		}
		name := fmt.Sprintf("../internal/scripts/stats/vel_%v.csv",speed)
		f,err := os.Create(name)

		fmt.Println(err)
		w := csv.NewWriter((f))
		w.WriteAll(speedList)
		w.Flush()
		defer f.Close()}
	// for _,r := range speedList{
		
	// }
// 	s.Wait(5*time.Second)
// 	getReadySim(s,robo)
// 	kicker_test(s,robo,1,to_shoot)
// 	s.Wait(5*time.Second)
// 	getReadySim(s,robo)
// 	kicker_test(s,robo,2,to_shoot)
// 	s.Wait(5*time.Second)
// 	getReadySim(s,robo)
// 	kicker_test(s,robo,5,to_shoot)
}
// Placerar ut bollen och roboten
func getReadySim(s *scripting.Script,id_type info.ID) info.Position{
	ball := info.Position{X: -2000, Y: 0}
	s.PlaceBall(ball)
	s.Place(id_type,info.Position{X: ball.X-50, Y: ball.Y})
	ok := true
	ball,ok = s.Ball()
	if !ok{
		ok = true
	}

	return ball
}
// Roboten ska gå mot sin föreberred pos i verklighete
//Placera ut bollen framför roboten
func getReady(s *scripting.Script,id_type info.ID) info.Position{
	
	move := activity.NewMoveToPosition(s.Team(),id_type,info.Position{X: -2700, Y: 0})
	fmt.Println("start")
	if !s.Run(move,16*time.Second){
		fmt.Println("dåligt")
	}
	fmt.Println("end")
	s.Wait(5*time.Second)
	ball,ok := s.Ball()
	
	if !ok{
		ok = true}
	return ball

}

	

// Säger åt den att gå närmare och sparka
func kicker_test(s *scripting.Script,id_type info.ID ,speed float32,to_shoot info.Position){
	// ball,ok3 := s.Ball()
	// if !ok3{
	// 	ok3 = false
	// }
	// Shoot_pos := info.Position{X:ball.X-200,Y:ball.Y}
	// move := activity.NewMoveToPosition(s.Team(),id_type,Shoot_pos)
	// if !s.Run(move, 16*time.Second) {
	// 	fmt.Println("FAIL: kom aldrig till positionen")
	// 	return
	// }
	kick := activity.NewKickBall(s.Team(),id_type,to_shoot)
	kick.SetKickSpeed(speed)
	s.Do(kick)
	ok2 := s.Run(kick, 4*time.Second)
	s.Stop(id_type)
	fmt.Println("kick klar:", ok2)
}

