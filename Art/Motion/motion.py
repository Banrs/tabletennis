"""The rig, the grip and the pose solver behind technique.py. Runs in Blender 5.3.
All construction is in metres, Z up, -Y toward the table. Rotations are world
deltas. A child inherits its parent's rotated rest offset, never a scaled limb.
"""
from pathlib import Path
import json, sys
from math import sin, cos, pi, radians as rad, degrees, sqrt, atan2
from mathutils import Vector as V, Matrix, Quaternion as Q

ROOT = Path(__file__).resolve().parent
sys.path.insert(0, str(ROOT))
REST = json.loads((ROOT / 'Skeleton/rest.json').read_text())
P = {b: V((v['position'][0], -v['position'][1], v['position'][2])) * .01
     for b,v in REST.items()}
PARENT = {b:v['parent'] for b,v in REST.items()}
ACTIVE = [b for b in P if b == 'pelvis' or PARENT[b] not in ('None','root','ik_foot_root','ik_hand_root','ik_hand_gun')]
CHECK = ('hand_r','foot_l','foot_r','head')
X,Y,Z = (V(axis) for axis in ((1,0,0),(0,1,0),(0,0,1)))
I = Q()
def turn(axis,d): return Q(axis, rad(d))
def rx(d): return turn(X,d)
def ry(d): return turn(Y,d)
def rz(d): return turn(Z,d)
def unit(x): return x.normalized()
def frame(x, guide):
    x = unit(x)
    z = unit(x.cross(guide))
    return Matrix((x,z.cross(x),z)).transposed().to_quaternion()
def align(a,b,c,d): return frame(c,d) @ frame(a,b).inverted()
def mix(x,y,t): return x + (y-x)*t
def clamp(x): return max(0,min(1,x))
def smooth(a,b,t):
    x = clamp((t-a)/(b-a))
    return x*x*(3-2*x)
def pulse(a,b,t): return sin(pi*clamp((t-a)/(b-a)))**2

def curve(t,*keys):
    """C1, slope-limited cubic splines through reference beats at irregular times."""
    if t<=keys[0][0]: return keys[0][1]
    if t>=keys[-1][0]: return keys[-1][1]
    def slope(i):
        if i==0 or i==len(keys)-1: return 0
        a,b,c=keys[i-1:i+2]
        l=(b[1]-a[1])/(b[0]-a[0])
        r=(c[1]-b[1])/(c[0]-b[0])
        return 0 if l*r<=0 else 2*l*r/(l+r)
    i=next(i for i in range(len(keys)-1) if t<=keys[i+1][0])
    a,b=keys[i:i+2]
    u=(t-a[0])/(b[0]-a[0])
    return mix(a[1],b[1],u*u*(3-2*u))+(b[0]-a[0])*u*(1-u)*((1-u)*slope(i)-u*slope(i+1))

# The rigid grasp in rest-hand coordinates. u points along the metacarpals, v
# toward the index knuckle, w out through the palm. The bat lies diagonally.
WR=P['hand_r']
u=unit((P['middle_01_r']+P['ring_01_r'])*.5-WR)
w=unit((P['index_01_r']-P['pinky_01_r']).cross(u))
v=u.cross(w)
GRIP= .060154*u - .002325*v + .038265*w
shaft=unit(.736*u+.675*v-.045*w)
side=unit(shaft.cross(w+.045*u-.045*v))
face=side.cross(shaft)
BAT_REST=Matrix((face,side,shaft)).transposed().to_quaternion()
BAT_ZERO=Matrix((-Y,Z,-X)).transposed().to_quaternion()
def bat(heading,elev,rise):
    return rz(heading) @ rx(-elev) @ ry(rise) @ BAT_ZERO

# Each target lies in bat coordinates (millimetres). Segment lengths are from
# the rig. Targets direct the next phalanx, they do not translate its joint.
CURL={
 'index': [(-16.69,-25.706,67.837),(-16.965,-46.656,83.15),(-19.817,-64.62,101.659)],
 'middle':[(12.019,-24.251,25.122),(22.467,-1.985,22.452),(15.663,21.691,20.165)],
 'ring':  [(13.92,-23.231,5.119),(22.558,-2.514,2.083),(18.452,19.697,.403)],
 'pinky': [(10.356,-20.928,-10.69),(21.257,-4.289,-15.212),(16.834,15.391,-18.258)],
 'thumb': [(6.386,32.115,13.593),(19.867,25.217,40.481),(19.838,-1.073,56.642)]
}
# Small metacarpal adjustments fitted against skinned hand vertices and edge
# midpoints on the supplied FBX. Values are rotation vectors in bat space, deg.
CUP={'index':(-.4096,-2.0037,-1.6213),'middle':(3.0928,-2.1243,-1.4793),
     'ring':(1.2032,1.4809,1.5705),'pinky':(-1.4862,2.5102,4.3973)}

def grip_pose():
    rel={}
    for digit,targets in CURL.items():
        chain=[digit+'_0'+str(i)+'_r' for i in (1,2,3)]
        if digit!='thumb':
            met=digit+'_metacarpal_r'
            off=V(CUP[digit])
            rel[met]=turn(BAT_REST@off,off.length)
            start=P[met]-WR+rel[met]@(P[chain[0]]-P[met])
        else: start=P[chain[0]]-WR
        for i,bone in enumerate(chain):
            if i<2: old=P[chain[i+1]]-P[bone]
            else: old=P[bone]-P[chain[i-1]]
            new=GRIP + BAT_REST @ (V(targets[i])*.001) - start
            # Transport each segment's roll from its predecessor.
            parent=rel.get(PARENT[bone],I)
            rel[bone]=(parent@old).rotation_difference(new)@parent
            start+=rel[bone]@old
    return rel
GRASP=grip_pose()

# Independent left-hand gestures. The open pose straightens the phalanges
# through the knuckles and spreads the fingers across the tossing palm.
def mirror(a): return V((-a.x,a.y,a.z))
LU,LV,LW=map(mirror,(u,v,w))
def free_hand(closed):
    rel={}
    for j,digit in enumerate(('index','middle','ring','pinky','thumb')):
        bones=[digit+'_0'+str(i)+'_l' for i in (1,2,3)]
        for i,bone in enumerate(bones):
            old=P[bones[i+1]]-P[bone] if i<2 else P[bone]-P[bones[1]]
            if digit=='thumb':
                direction=(LU+LV*(.93-.16*i)+LW*.05 if not closed
                           else LU*(1-.45*i)+LV*(.34-.60*i)+LW*(.98-.24*i))
            elif closed:
                direction=turn(LV,-(62,147,211)[i]-j*3)@LU
            else:
                direction=LU+LV*(.115-j*.082)+LW*(.012+i*.032)
            before=rel.get(PARENT[bone],I)
            rel[bone]=(before@old).rotation_difference(direction)@before
    return rel
FLAT,FIST=free_hand(False),free_hand(True)

class Pose:
    def __init__(self,pelvis):
        self.p={'pelvis':pelvis}
        self.q={}
    def put(self,b,q):
        self.q[b]=q.normalized()
        if b!='pelvis':
            a=PARENT[b]
            self.p[b]=self.p[a]+self.q[a]@(P[b]-P[a])
        return self.p[b]
    def joint(self,b):
        a=PARENT[b]
        return self.p[a]+self.q[a]@(P[b]-P[a])
    def leg(self,s,ankle,footq,toeq,flare):
        tag='_r' if s<0 else '_l'
        a,b,c='thigh'+tag,'calf'+tag,'foot'+tag
        hip=self.joint(a)
        ab,bc=P[b]-P[a],P[c]-P[b]
        d=ankle-hip
        D=d.length
        if D>=ab.length+bc.length: raise ValueError(('leg reach',tag,D))
        f=d.normalized()
        knee_dir=rz(s*flare)@(-Y)
        l=(D*D+ab.length_squared-bc.length_squared)/(2*D)
        shin=unit(knee_dir-knee_dir.dot(f)*f)
        knee=hip+l*f+sqrt(ab.length_squared-l*l)*shin
        # Use a lateral hinge axis, independent of how far this knee bends.
        hinge=unit(f.cross(shin))
        for name,old,new in [(a,ab,knee-hip),(b,bc,ankle-knee)]:
            q=align(old,-X,new,hinge)
            self.put(name,q)
            for i in ('01','02'):
                self.put(name[:-2]+'_twist_'+i+tag,q)
        self.put(c,footq)
        self.put('ball'+tag,toeq)
    def arm(self,s,upper,lower,hand,relax=0,opening=0,fist=0,flat=FLAT):
        tag='_r' if s<0 else '_l'
        a,b,c='upperarm'+tag,'lowerarm'+tag,'hand'+tag
        ab,bc=P[b]-P[a],P[c]-P[b]
        # The hinge normal fixes humeral roll. Decompose the remaining palm
        # orientation into axial roll of the radius and pure wrist swing.
        qa=align(ab,bc,upper,lower)
        hinge=align(bc,-ab,lower,-upper)
        roll=(hinge.inverted()@hand)
        axis=unit(bc)
        theta=2*atan2(V(roll[1:]).dot(axis),roll.w)
        theta=(theta+pi)%(2*pi)-pi
        def twist(t): return hinge @ Q(axis,t*theta)
        self.put(a,qa)
        # Mild shoulder blend avoids putting all humeral rotation at the socket.
        neutral=(self.q['clavicle'+tag]@ab).rotation_difference(upper)@self.q['clavicle'+tag]
        self.put('upperarm_twist_01'+tag,neutral.slerp(qa,.73))
        self.put('upperarm_twist_02'+tag,neutral.slerp(qa,.94))
        self.put(b,twist(.12))
        self.put('lowerarm_twist_02'+tag,twist(.43))
        self.put('lowerarm_twist_01'+tag,twist(.84))
        self.put(c,hand)
        if s<0:
            self.axial=degrees(theta)
            self.bend=degrees((hand@bc).angle(lower))
            for bone,rel in GRASP.items(): self.put(bone,hand@rel)
        else:
            self.free_roll=degrees(theta)
            for name in ACTIVE:
                if not name.endswith('_l') or name.split('_')[0] not in CURL: continue
                digit,num,_=name.split('_')
                amount={'index':.45,'middle':.7,'ring':1,'pinky':1.25,'thumb':.36}[digit]
                bend={'metacarpal':0,'01':-6,'02':-20,'03':-28}[num]*(1+relax)
                finger=turn(LV,amount*bend)
                if num!='metacarpal':
                    if opening: finger=finger.slerp(flat[name],opening)
                    if fist: finger=finger.slerp(FIST[name],fist)
                self.put(name,hand@finger)

def solve(name,t,style):
    """Style is the module that draws the moves. It gives the choreography, the steps and the grip."""
    a=style.choreography(name,t)
    r=Pose(V((a['x'],a['y'],a['h']))*.001)
    h,c,l,k=a['hip'],a['chest'],a['lean'],a['tilt']
    r.put('pelvis',rz(h)@ry(.34*k)@rx(.46*l))
    for j,d in enumerate((.19,.39,.59,.83,1.)):
        r.put('spine_0'+str(j+1),rz(mix(h,c,d))@ry(k*mix(.34,1,d))@rx(l*mix(.46,1,d)))
    head=rz(a['head'])@rx(a['nod'])
    if a['bank']: head=head@ry(a['bank'])
    for j,d in enumerate((.41,.78)):
        r.put('neck_0'+str(j+1),r.q['spine_05'].slerp(head,d))
    r.put('head',head)
    for s,tag in [(-1,'_r'),(1,'_l')]:
        ankle,fq,toe,flare=style.step(name,s,t,a)
        r.leg(s,ankle,fq,toe,flare)
        r.put('clavicle'+tag,r.q['spine_05']@rz(a['pro' if s<0 else 'lpro']))
    def humerus(s,angle,spread):
        return rx(-angle)@ry(-s*spread)@(-Z)
    # The playing wrist has two swing coordinates relative to the bat.
    # Its roll follows the forearm. The grip remains rigid throughout.
    paddle=bat(a['yaw'],a['pitch'],a['rise'])
    hand=paddle@style.mount.inverted()
    fore=style.forearm(a,hand)
    upper=humerus(-1,a['arm'],a['out'])
    r.arm(-1,upper,fore,hand)
    if a['swivel']:
        # Swivel the elbow on the shoulder-to-wrist axis. This opens the
        # armpit without displacing the wrist or changing the racket path.
        # Re-solve forearm roll in the new hinge plane and keep the original
        # endpoint to avoid a second round of floating-point error.
        target=r.p['hand_r']
        around=turn(target-r.p['upperarm_r'],a['swivel'])
        r.arm(-1,around@upper,around@fore,hand)
        r.p['hand_r']=target
    for bone,rel in style.fingers(name,t).items(): r.put(bone,hand@rel)
    r.grip=r.p['hand_r']+hand@style.grip
    r.bat=paddle
    r.blade=r.grip+paddle@Z*style.centre
    upper=rz(c*.68)@humerus(1,a['larm'],a['lout'])
    lower=rz(a['laz'])@rx(-a['lup'])@(-Y)
    ref=align(P['hand_l']-P['lowerarm_l'],P['upperarm_l']-P['lowerarm_l'],lower,-upper)
    left=turn(lower,a['lsup'])@ref
    if a['palm']:
        line=rz(a['laz'])@rx(-a['handtilt'])@(-Y)
        left=left.slerp(align(LU,LW,line,Z),a['palm'])
    if a['show']:
        left=left.slerp(align(LU,LW,lower,-Y),a['show'])
    r.arm(1,upper,lower,left, max(-.95,(a['lup']-21)*.032),a['opening'],a['fist'],style.FLAT)
    r.palm=r.p['hand_l']+left@(.069*LU+.04282*LW)
    return r

def data(v): return [round(x,8) for x in v]
def continuous(q,track):
    if track and sum(a*b for a,b in zip(q,track[-1][-4:]))<0: q=-q
    return data(q)
