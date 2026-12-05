"""Numerical, format and malformed-input checks. No external dependencies."""
import base64
import hashlib
import json
import math
import struct
import unittest

from basis import FAMILIES
from generate import HERE, TAPS, WAVES, index
from pack_raster import pack


def asymmetric_fixture():
    # Deliberately synthetic; two opposite sensor azimuths have different PSFs.
    center=[0,0,0,0,4,0,0,0,0]
    outer=[0,0,0,0,1,3,0,0,0]
    return dict(name='Synthetic directional pupil',category='artistic',source='Original test fixture',
                license='GPL-3.0-only',attribution='FLX test suite',assumptions='Synthetic 3x3 impulse grids',
                fieldDegrees=15,focalLengthMm=50,focusM=[2],aperture=[4],azimuthDeg=[0,180],field=[0,1],
                signedDefocus=[0,1],wavelengthNm=[550],taps=16,
                kernels=[dict(pixels=p,pitchMm=.4,throughput=.75)
                         for p in (center,center,center,outer,center,center,center,center)])


class OpticsChecks(unittest.TestCase):
    def test_dispersion(self):
        for nd,vd in [(1.67125,48),(1.689,30.9)]:
            f,d,c=(index(nd,vd,w) for w in WAVES)
            self.assertAlmostEqual(d,nd)
            self.assertAlmostEqual((d-1)/(f-c),vd)

    def test_files(self):
        root=HERE.parent.parent/'windows/engine/data/lens-profiles'
        designs=json.loads((HERE/'designs.json').read_bytes())
        for key,d in designs.items():
            p=json.loads((root/(key+'.flxpsf')).read_bytes())
            self.assertEqual(p['opticalDesign'],d)
            self.assertLess(abs(p['focalLengthMm']/d['focalMm']-1),d.get('nominalFocalTolerance',.005))
            raw=base64.b64decode(p['payload'],validate=True)
            self.assertEqual(hashlib.sha256(raw).hexdigest(),p['payloadSha256'])
            total=math.prod(len(p[axis]) for axis in ['aperture','focusM','signedDefocus','field','wavelengthNm'])
            self.assertEqual(len(raw),6*TAPS*total)
            taps=list(struct.iter_unpack('<hhH',raw))
            for start in range(0,len(taps),TAPS):
                node=taps[start:start+TAPS]
                self.assertGreater(sum(t[2] for t in node),.25*65535)
                self.assertLessEqual(sum(t[2] for t in node),65535+TAPS)
                self.assertLessEqual(max(math.hypot(x,y) for x,y,_ in node),32768)

    def test_starter_pupils(self):
        root = HERE.parent.parent/'windows/engine/data/lens-profiles'
        profiles = {path.stem: json.loads(path.read_bytes()) for path in root.glob('[0-9]*.flxpsf')}
        self.assertEqual(set(profiles), {m.key for m in FAMILIES} | {'10-tessar'})

        def spot(key, field=0, signed=-1, wave=1, aperture=0):
            p = profiles[key]
            index = (((aperture*len(p['field'])+field)*len(p['signedDefocus'])+
                      p['signedDefocus'].index(signed))*len(p['wavelengthNm'])+wave)
            n = p['taps']
            raw = base64.b64decode(p['payload'], validate=True)
            self.assertEqual(hashlib.sha256(raw).hexdigest(), p['payloadSha256'])
            return [(x*p['supportMm']/32767, y*p['supportMm']/32767, w/65535)
                    for x,y,w in struct.iter_unpack('<hhH', raw[6*n*index:6*n*(index+1)]) if w]

        def rim(spot):
            edge = max(math.hypot(x,y) for x,y,_ in spot)
            return sum(w for x,y,w in spot if math.hypot(x,y) > 0.8*edge)/sum(w for _,_,w in spot)

        def variance(spot, axis):
            mass = sum(p[2] for p in spot)
            center = sum(p[axis]*p[2] for p in spot)/mass
            return sum((p[axis]-center)**2 * p[2] for p in spot)/mass

        self.assertLess(rim(spot('01-apodized-stf')), 0.15)
        self.assertGreater(rim(spot('02-soap-bubble')), 0.75)
        off = spot('03-petzval',field=2)
        self.assertGreater(variance(off,1)/variance(off,0), 8)
        self.assertLess(sum(w for _,_,w in spot('04-ultra-fast',field=2)), 0.55)
        self.assertGreater(sum(w for _,_,w in spot('04-ultra-fast',field=2,aperture=2)), 0.75)
        soft = spot('05-soft-focus',signed=0)
        core = sum(w for x,y,w in soft if math.hypot(x,y)<0.005)
        self.assertTrue(0.6 < core < 0.8)
        self.assertGreater(max(math.hypot(x,y) for x,y,_ in soft), 1)
        self.assertEqual(spot('06-modern-apo',wave=0),spot('06-modern-apo',wave=2))
        ana = spot('07-anamorphic')
        self.assertAlmostEqual(math.sqrt(variance(ana,1)/variance(ana,0)), 2, delta=0.1)
        self.assertEqual(profiles['07-anamorphic']['offsetFrame'],'sensor')
        ring = [math.hypot(x,y) for x,y,_ in spot('08-mirror')]
        self.assertTrue(0.50 < min(ring)/max(ring) < 0.56)
        self.assertLess(rim(spot('09-sonnar')),rim(spot('09-sonnar',signed=1)))
        center = variance(spot('10-tessar',signed=0),0)
        self.assertGreater(variance(spot('10-tessar',signed=0,field=2),0),2*center)

    def test_raster_centroid(self):
        p=pack(asymmetric_fixture())
        raw=base64.b64decode(p['payload'])
        stride=6*p['taps']
        samples=list(struct.iter_unpack('<hhH',raw[3*stride:4*stride]))
        avg=sum(x*w for x,y,w in samples)/sum(w for x,y,w in samples)*p['supportMm']/32767
        self.assertAlmostEqual(avg,.3,places=4)
        self.assertAlmostEqual(sum(w for x,y,w in samples)/65535,.75,places=4)
        self.assertEqual(p['azimuthDeg'],[0,180])
        self.assertEqual(p['category'],'artistic')

    def test_reject_invalid(self):
        for key,value in [('azimuthDeg',[0,360]),('taps',0),('license',''),('category','unknown'),('kernels',[])]:
            f=asymmetric_fixture()
            f[key]=value
            with self.assertRaises(ValueError):
                pack(f)
        for curve in ([[[1,.5],[1,.5]]],[[[1]]],[[[1,0]]],[[[1,1.2]]],[[1,.5]]):
            f=asymmetric_fixture()
            f['relativeIllumination']=curve
            with self.assertRaises(ValueError):
                pack(f)
        f=asymmetric_fixture()
        f['relativeIllumination']=[[[1,.5]]]
        self.assertEqual(pack(f)['relativeIllumination'],[[[1,.5]]])
        f=asymmetric_fixture()
        f['kernels'][0]['pixels']=[-1]*9
        with self.assertRaises(ValueError):
            pack(f)


if __name__=='__main__':
    unittest.main()
