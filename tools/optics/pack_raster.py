"""Pack user-supplied calibrated PSF grids into an importable FLX v1 atlas.

The input includes the profile metadata and axes described in the v1 schema.
Each entry in kernels contains a square, odd-sized, row-major nonnegative
intensity grid in pixels, its pitchMm, optional originPx and throughput.
The origin is the same all-channel reference, in zero-based pixel centres.
"""
import argparse
import base64
import hashlib
import json
import math
import struct
from pathlib import Path


def ordered_pixels(kernel):
    pixels = kernel['pixels']
    side = math.isqrt(len(pixels))
    if side*side != len(pixels) or side%2 != 1 or side>511:
        raise ValueError('Each kernel must be an odd square, at most 511 pixels wide.')
    pitch = kernel['pitchMm']
    ox,oy = kernel.get('originPx',[(side-1)/2]*2)
    if not all(map(math.isfinite,(pitch,ox,oy))) or pitch<=0:
        raise ValueError('Invalid raster scale or origin')
    def morton(x,y):
        return sum(((x>>b&1) + 2*(y>>b&1)) << (2*b) for b in range(9))
    samples = []
    for i,energy in enumerate(pixels):
        if not math.isfinite(energy) or energy<0:
            raise ValueError('PSF intensities must be finite and nonnegative')
        if energy:
            y,x=divmod(i,side)
            samples.append((morton(x,y),(x-ox)*pitch,(y-oy)*pitch,energy))
    if not samples:
        raise ValueError('Empty PSF')
    return sorted(samples)


def quadrature(kernel, taps):
    samples = ordered_pixels(kernel)
    total = sum(v[3] for v in samples)
    # Equal-energy bins along the same Morton order. Taking each bin's
    # centroid preserves the measured first moment, including lateral colour.
    index = 0
    left = samples[0][3]/total
    result=[]
    for _ in range(taps):
        x=y=0.
        need=1/taps
        while need>1e-14:
            take=min(left,need)
            x+=take*samples[index][1]
            y+=take*samples[index][2]
            left-=take
            need-=take
            if left<=1e-15 and index<len(samples)-1:
                index+=1
                left=samples[index][3]/total
            elif left<=1e-15:
                break
        result.append((x*taps,y*taps))
    return result


def pack(doc):
    p=dict(doc)
    for key in ('name','category','source','attribution','license','assumptions'):
        if not isinstance(p.get(key),str) or not p[key].strip():
            raise ValueError('Missing metadata: '+key)
    if p['category'] not in ('measured','patent-simulation','published-prescription','historical-reconstruction','generic-design','artistic'):
        raise ValueError('Unknown provenance category')
    if p.get('offsetFrame', 'radial') not in ('radial','sensor') or type(p.get('preserveCore',False)) is not bool:
        raise ValueError('Invalid PSF frame or core flag')
    shading = p.get('defaultPupilShading', 0)
    if type(shading) not in (int,float) or not 0 <= shading <= 100:
        raise ValueError('Invalid default pupil shading')
    grid=[p['focusM'],p['aperture'],p.get('azimuthDeg',[0]),p['field'],p['signedDefocus'],p['wavelengthNm']]
    ranges=[(.001,1e6),(.1,512),(0,360),(0,1),(-1,1),(350,800)]
    for axis,(lo,hi) in zip(grid,ranges):
        if not 1<=len(axis)<=16 or any(not lo<=n<=hi for n in axis) or any(b<=a for a,b in zip(axis,axis[1:])):
            raise ValueError('Invalid or non-increasing calibration axis')
    if grid[2][-1]>=360 or not 0<p['fieldDegrees']<90 or not 0<p['focalLengthMm']<math.inf:
        raise ValueError('Invalid image scale or azimuth')
    if 'relativeIllumination' in p:
        # Corner falloff relative to the axis, nested focus x aperture x field.
        ri = p['relativeIllumination']
        shape_ok = (isinstance(ri,list) and len(ri)==len(grid[0]) and
                    all(isinstance(a,list) and len(a)==len(grid[1]) for a in ri) and
                    all(isinstance(f,list) and len(f)==len(grid[3]) for a in ri for f in a))
        if not shape_ok or any(type(v) not in (int,float) or not 0<v<=1 for a in ri for f in a for v in f):
            raise ValueError('Relative illumination must match focus, aperture and field axes, values in (0,1]')
    taps = p['taps']
    kernels = p.pop('kernels')
    if (type(taps) is not int or not 1<=taps<=128 or len(kernels)!=math.prod(map(len,grid))
            or len(kernels)*taps*8>12*1024*1024):
        raise ValueError('Kernel count, tap count or atlas size out of range')
    samples=[]
    support=0.
    for kernel in kernels:
        throughput=kernel.get('throughput',1)
        if not 0<throughput<=1:
            raise ValueError('Throughput must be in (0,1]')
        mass=round(65535*throughput)
        if not mass:
            raise ValueError('Throughput below v1 precision')
        for i,(x,y) in enumerate(quadrature(kernel,taps)):
            weight=round((i+1)*mass/taps)-round(i*mass/taps)
            samples.append((x,y,weight))
            support=max(support,math.hypot(x,y))
    support=max(support,1e-12)
    raw=b''.join(struct.pack('<hhH',round(32767*x/support),round(32767*y/support),w) for x,y,w in samples)
    p.update(format='flx-psf-atlas',version=1,supportMm=support,
             payloadSha256=hashlib.sha256(raw).hexdigest(),payload=base64.b64encode(raw).decode())
    return p


if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('input',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    result=pack(json.loads(args.input.read_bytes()))
    args.output.write_bytes((json.dumps(result,ensure_ascii=False,separators=(',',':'))+'\n').encode())
