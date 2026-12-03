"""Numerical, format and malformed-input checks. No external dependencies."""
import base64
import hashlib
import json
import math
import struct
import unittest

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
            self.assertLess(abs(p['focalLengthMm']/d['focalMm']-1),.005)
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
        f=asymmetric_fixture()
        f['kernels'][0]['pixels']=[-1]*9
        with self.assertRaises(ValueError):
            pack(f)


if __name__=='__main__':
    unittest.main()
