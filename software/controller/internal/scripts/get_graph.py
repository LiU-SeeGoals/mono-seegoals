import matplotlib
matplotlib.use("Agg") 
import matplotlib.pyplot as plt
import numpy as np
plt.figure()
# använd apk add python3 py3-pip    apk add python3 py3-pip     apk add py3-matplotlib py3-numpy
for i in range(5,65,5):
    try:
        step = i/10
        if step.is_integer():
            step = int(step)
            data = np.loadtxt(f"stats/vel_{step}.csv", delimiter=",", skiprows=1)
        else:
            data = np.loadtxt(f"stats/vel_{step}.csv", delimiter=",", skiprows=1)
        plt.clf()
        t = data[:,0]
        speed = data[:,1]
        plt.plot(t,speed)
        plt.xlabel("t")
        plt.ylabel("v")
        plt.savefig(f"graphs/graph_{step}.png")

    except FileNotFoundError:
        pass

