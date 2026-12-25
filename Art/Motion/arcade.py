"""The hand on the game's paddle, fitted by hand, and how the forearm follows it."""
import json
from motion import P,ROOT,V,Q,Z,rad,sin,cos,turn,unit,v
class Hold:
    def __init__(self,fit):
        self.mount=Q(fit['bat'])
        self.grip=V(fit['grip_m'])
        self.rel={k:Q(q) for k,q in fit['bones'].items()}
        # Seat the distal pads, leaving a small compression allowance.
        for finger,angle in zip(('index','middle','ring','pinky','thumb'),(1.53,1.12,.68,1.02,-.68)):
            b=finger+'_03_r'
            self.rel[b]=turn(self.mount@Z,angle)@self.rel[b]
GAME=Hold(json.loads((ROOT/'shakehand.json').read_text())['arcade'])

# Express the wrist swing in the anatomical frame. The forearm solver takes
# care of axial rotation, including the two radius twist bones.
line=unit(P['hand_r']-P['lowerarm_r'])
radial=unit(v-line*line.dot(v))
volar=unit(radial.cross(line))
def forearm(a,hand):
    u=rad(a['ulnar']);f=rad(a['flex'])
    return hand@((line*cos(u)+radial*sin(u))*cos(f)-volar*sin(f))
