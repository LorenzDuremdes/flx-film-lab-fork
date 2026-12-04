"""Generate FLX v1 ray-quadrature PSF atlases. Python 3 standard library."""
import argparse
import base64
import hashlib
import json
import math
import re
import struct
from pathlib import Path

from basis import FAMILIES, generate_family

HERE = Path(__file__).resolve().parent
WAVES = [486.13, 587.56, 656.27]
FIELDS = [0, 0.5, 1]
DEFOCUS = [-1, -0.5, 0, 0.5, 1]
FOCUS = [1.5, 4]
TAPS = 64


def index(nd, abbe, wave):
    if nd == 1:
        return 1
    b = (nd-1) / (abbe*(WAVES[0]**-2 - WAVES[2]**-2))
    return nd + b*(wave**-2 - WAVES[1]**-2)


def paraxial(surfaces, stop, height, slope, wave):
    """Transport a paraxial ray up to the specified vertex plane."""
    n = 1
    for radius, gap, nd, abbe, _ in surfaces[:stop]:
        after = index(nd, abbe, wave)
        slope = (n*slope - ((after-n)/radius if radius else 0)*height)/after
        height += gap*slope
        n = after
    return height, slope


def trace(surfaces, stop, stop_radius, h, k, dx, dy, wave, image_z):
    # Begin ahead of all spherical caps. The incoming ray crosses z=0 at h,k.
    iz = -50
    length = math.sqrt(1+dx*dx+dy*dy)
    x,y,z = h+iz*dx,k+iz*dy,iz
    dx,dy,dz = dx/length,dy/length,1/length
    vertex, n = 0, 1
    for j,(r,gap,nd,abbe,clear) in enumerate(surfaces):
        if r:
            oz = z-vertex-r
            b = x*dx+y*dy+oz*dz
            disc = b*b - (x*x+y*y+oz*oz-r*r)
            if disc <= 0:
                return None
            t = -b-math.copysign(math.sqrt(disc),r)
        else:
            t = (vertex-z)/dz
        if t < -1e-7:
            return None
        x,y,z = x+t*dx,y+t*dy,z+t*dz
        if x*x+y*y > (min(clear,stop_radius) if j==stop else clear)**2:
            return None
        after = index(nd,abbe,wave)
        if n != after:
            nx,ny,nz = (x/r,y/r,(z-vertex-r)/r) if r else (0,0,-1)
            cosine = -(dx*nx+dy*ny+dz*nz)
            ratio = n/after
            discr = 1-ratio*ratio*(1-cosine*cosine)
            if discr <= 0 or cosine <= 0:
                return None
            bend = ratio*cosine-math.sqrt(discr)
            dx,dy,dz = ratio*dx+bend*nx,ratio*dy+bend*ny,ratio*dz+bend*nz
        vertex += gap
        n = after
    travel = (image_z-z)/dz
    return x+travel*dx,y+travel*dy


def generate(design):
    scale = design['scale']
    surfaces = [(r*scale,d*scale,n,v,a) for r,d,n,v,a in design['surfaces']]
    stop = design['stop']
    vertex = sum(row[1] for row in surfaces)
    a,c = paraxial(surfaces,len(surfaces),1,0,WAVES[1])
    focal, bfl = -1/c,-a/c
    if abs(focal/design['focalMm']-1) > design.get('nominalFocalTolerance', .005):
        raise ValueError(f'Unexpected paraxial focal length {focal}')
    if 'backFocalMm' in design and abs(bfl/design['backFocalMm']-1) > .006:
        raise ValueError(f'Unexpected back focal length {bfl}')
    raw, support, least = [], 0, TAPS
    # Fixed antipodal pupil labels retain correspondence between all nodes.
    pupil = []
    for i in range(TAPS//2):
        r = math.sqrt((i+.5)/(TAPS//2))
        t = i*math.pi*(3-math.sqrt(5))
        x,y = r*math.cos(t),r*math.sin(t)
        pupil.extend([(x,y),(-x,-y)])
    for distance in FOCUS:
        v = 1/(1000*distance)
        hp,sp = paraxial(surfaces,len(surfaces),1,v,WAVES[1])
        sensor = vertex-hp/sp
        for fno in design['apertures']:
            astop = paraxial(surfaces,stop,1,0,WAVES[1])[0]
            rs = abs(astop)*focal/(2*fno)
            for field in FIELDS:
                slope = math.tan(math.radians(design['fieldDegrees']*field))
                for signed in DEFOCUS:
                    vergence = (1+signed)*v
                    def aim(u,w,wave):
                        ah = paraxial(surfaces,stop,1,vergence,wave)[0]
                        offset = paraxial(surfaces,stop,0,slope,wave)[0]
                        x,y = (rs*u-offset)/ah,rs*w/ah
                        return trace(surfaces,stop,rs,x,y,slope+x*vergence,y*vergence,wave,sensor)
                    chief = aim(0,0,WAVES[1])
                    if chief is None:
                        raise ValueError('Green chief ray misses the sensor')
                    for wave in WAVES:
                        live = 0
                        for u,w in pupil:
                            point = aim(u,w,wave)
                            if point is None:
                                raw.append((0,0,0))
                                continue
                            x,y = point[0]-chief[0],point[1]-chief[1]
                            support = max(support, math.hypot(x,y))
                            raw.append((x,y,1))
                            live += 1
                        least = min(least,live)
    if least < TAPS//4 or support <= 0:
        raise ValueError(f'Insufficient pupil coverage ({least}/{TAPS})')
    packed = b''.join(struct.pack('<hhH',round(32767*x/support),round(32767*y/support),
                                  round(65535*w/TAPS)) for x,y,w in raw)
    return dict(format='flx-psf-atlas',version=1,name=design['name'],category=design['category'],
                source=design['source'],attribution=design['attribution'],license='GPL-3.0-only (FLX-generated atlas)',
                assumptions=design['assumptions'],opticalDesign=design,fieldDegrees=design['fieldDegrees'],
                focalLengthMm=round(focal,8),backFocalMm=round(bfl,8),supportMm=round(support,8),field=FIELDS,signedDefocus=DEFOCUS,
                aperture=design['apertures'],focusM=FOCUS,wavelengthNm=WAVES,taps=TAPS,
                minRays=least,payloadSha256=hashlib.sha256(packed).hexdigest(),
                payload=base64.b64encode(packed).decode())


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--designs',type=Path,default=HERE/'designs.json')
    parser.add_argument('--output',type=Path,default=HERE.parent.parent/'windows/engine/data/lens-profiles')
    parser.add_argument('--check',action='store_true',help='verify committed profiles byte for byte')
    args=parser.parse_args()
    args.output.mkdir(parents=True,exist_ok=True)
    candidates = ((key, generate(design)) for key,design in json.loads(args.designs.read_text(encoding='utf8')).items())
    if args.designs.resolve() == (HERE/'designs.json').resolve():
        from itertools import chain
        candidates = chain(candidates, ((m.key, generate_family(m)) for m in FAMILIES))
    for key,profile in candidates:
        if not re.fullmatch(r'[a-z0-9-]{1,60}',key):
            raise ValueError('Invalid design ID')
        dest=args.output/(key+'.flxpsf')
        encoded=(json.dumps(profile,ensure_ascii=False,separators=(',',':'))+'\n').encode()
        if args.check:
            if dest.read_bytes()!=encoded:
                raise ValueError(f'Non-reproducible profile: {dest}')
        else:
            dest.write_bytes(encoded)
        print(f"{key}: {profile['focalLengthMm']:.4f} mm, support {profile['supportMm']:.4f} mm")


if __name__ == '__main__':
    main()
