"""Resize the supplied GLB in its own coordinates, preserving the packed PBR asset."""
from pathlib import Path
import struct,json
import numpy as np

HERE=Path(__file__).resolve().parent
SOURCE=HERE.parent/'Exports/SM_Paddle.glb'
ARCADE=SOURCE.with_name('SM_PaddleArcade.glb')
REAL=HERE/'.work/real.glb'

class Paddle:
    def __init__(self,path):
        with path.open('rb') as f:
            magic,version,length,n,kind=struct.unpack('<4sIII4s',f.read(20))
            assert (magic,version,kind)==(b'glTF',2,b'JSON')
            self.g=json.loads(f.read(n))
            self.bin=bytearray(f.read())
        self.parts=self.g['meshes'][0]['primitives']
    def field(self,i,name='POSITION'):
        p=self.parts[i]
        a=self.g['accessors'][p['indices'] if name=='indices' else p['attributes'][name]]
        v=self.g['bufferViews'][a['bufferView']]
        assert 'byteStride' not in v
        return np.frombuffer(self.bin,offset=8+v.get('byteOffset',0)+a.get('byteOffset',0),
            count=a['count']*dict(VEC3=3,VEC4=4,SCALAR=1,VEC2=2)[a['type']],
            dtype={5126:'<f4',5123:'<u2',5125:'<u4'}[a['componentType']]).reshape(a['count'],-1)
    def geometry(self,i):
        v=self.field(i).astype(float)[:,[0,2,1]]
        v[:,1]*=-1
        return v,self.field(i,'indices').astype(np.int32).reshape(-1,3)
    def write(self,path):
        raw=json.dumps(self.g,separators=(',',':'),ensure_ascii=False).encode()
        raw+=b' '*(-len(raw)%4)
        with path.open('wb') as f:
            f.write(struct.pack('<4sIII4s',b'glTF',2,20+len(raw)+len(self.bin),len(raw),b'JSON'))
            f.write(raw);f.write(self.bin)

def unit(x): return x/np.maximum(1.e-12,np.linalg.norm(x,axis=1)[:,None])
def ease(t):
    u=np.clip(t,0,1)
    return u*u*(3-2*u)
def reshape(v,game):
    # glTF Y-up. The project uses Blender Z-up. The grip insert and laminations
    # share vertices at their seams, so apply one continuous map to all parts.
    x,h,y=v.T
    base,top,edge,thick=(55,283,109,8.5) if game else (50,207,75,6.9)
    scale=base/50
    shaft=(15.5 if game else 14.5)/17
    # Preserve the cheek width under the fingers, bring in the flared butt.
    width=shaft+(scale*.976-shaft)*ease((h+50)/40)
    # The bare wood fans out below the rubber line. Blend *outside* the
    # handle cheeks to keep the bevel, central stripe and lens undistorted.
    wing=ease((abs(y)-12.9)/29)*ease((h-22)/20)
    face=ease((h-50)/1.05)
    side=width+(edge/75.3-width)*(wing+(1-wing)*face)
    breadth=scale+(thick/6.9-scale)*(1-(1-ease((h-31)/19))*(1-wing))
    # Tape stands 0.3 mm proud of the source crown. Include it in the envelope.
    length=scale*h+np.maximum(0,h-50)*((top-base)/157.3-scale)
    return np.array([x*breadth,length,y*side]).T

def build(game=True):
    obj=Paddle(SOURCE)
    for i,p in enumerate(obj.parts):
        v=obj.field(i)
        old=v.astype(float)*1000
        points=reshape(old,game)
        v[:]=points*.001
        acc=obj.g['accessors'][p['attributes']['POSITION']]
        acc.update(min=v.min(0).tolist(),max=v.max(0).tolist())
        jac=np.stack([(reshape(old+e,game)-reshape(old-e,game))/.002 for e in .001*np.eye(3)],axis=-1)
        normal=obj.field(i,'NORMAL');tangent=obj.field(i,'TANGENT')
        assert np.linalg.det(jac).min()>.2
        n=unit(np.linalg.solve(jac.transpose(0,2,1),normal[...,None])[...,0])
        t=(jac@tangent[:,:3,None])[...,0]
        # Some lens and binding UVs collapse to a point. In those faces the
        # source tangent points along the normal. Use a stable in-plane axis.
        t-=n*(n*t).sum(1)[:,None]
        bad=np.linalg.norm(t,axis=1)<.001
        base=np.where(abs(n[bad,1:2])<.90,[0.,1.,0.],[0.,0.,1.])
        t[bad]=base-n[bad]*(base*n[bad]).sum(1)[:,None]
        normal[:]=n
        tangent[:,:3]=unit(t)
    node=obj.g['nodes'][0];node['name']=obj.g['meshes'][0]['name']='SM_PaddleArcade' if game else 'Review_Paddle'
    node['extras'].update(blade_mm=[17,218,228] if game else [13.8,150,157],
        handle_mm=[110,31] if game else [100,29],blade_centre_m=[0,0,.169 if game else .1285])
    dest=ARCADE if game else REAL
    dest.parent.mkdir(exist_ok=True)
    obj.write(dest)
    test=Paddle(dest)
    source=Paddle(SOURCE)
    for k in ('materials','textures','images','samplers','bufferViews'):
        assert test.g[k]==source.g[k]
    for image in source.g['images']:
        view=source.g['bufferViews'][image['bufferView']]
        start=8+view.get('byteOffset',0)
        end=start+view['byteLength']
        assert test.bin[start:end]==source.bin[start:end]
    for i in range(len(test.parts)):
        for k in ('indices','TEXCOORD_0'):
            assert np.array_equal(test.field(i,k),source.field(i,k))
        n,t=test.field(i,'NORMAL'),test.field(i,'TANGENT')[:,:3]
        for vec in (n,t):assert np.allclose(np.linalg.norm(vec,axis=1),1,atol=1e-6)
        assert abs((n*t).sum(1)).max()<1.e-6
    xyz=np.vstack([test.geometry(i)[0] for i in range(len(test.parts))])*1000
    span=[np.ptp(xyz[xyz[:,2]>=(55 if game else 50)-.001,0]),np.ptp(xyz[:,1]),np.ptp(xyz[:,2]),
          np.ptp(xyz[xyz[:,2]<0,1])]
    print(dest.name,'thickness, breadth, length, grip width (mm)',np.round(span,3))
    assert np.allclose(span,[17,218,338,31] if game else [13.8,150,257,29],atol=.006)
    assert np.allclose(xyz[:,2].min(),-55 if game else -50)
    assert test.geometry(7)[0][:,0].min()>0 and test.geometry(8)[0][:,0].max()<0
    return test
if __name__=='__main__':
    import sys
    build(False)
    if '--real' not in sys.argv: build(True)
