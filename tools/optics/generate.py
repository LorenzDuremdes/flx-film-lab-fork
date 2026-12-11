"""Generate FLX v1 ray-quadrature PSF atlases. Python 3 standard library."""
import argparse
import base64
import bisect
import hashlib
import json
import math
import re
import struct
from pathlib import Path

from basis import FAMILIES, RELEASES, generate_family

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


def options(row):
    return row[5] if len(row) > 5 else {}


def paraxial(surfaces, stop, height, slope, wave):
    """Transport a paraxial ray up to the specified vertex plane.

    Indices carry the direction of travel: after a mirror they change sign,
    and gaps are negative while light runs back towards the object, so the
    usual y-nu transfer holds for catadioptric designs too.
    """
    n = 1
    for row in surfaces[:stop]:
        radius, gap, nd, abbe = row[:4]
        if options(row).get('mirror'):
            after = -n
        else:
            after = math.copysign(index(nd, abbe, wave), n)
        slope = (n*slope - ((after-n)/radius if radius else 0)*height)/after
        height += gap*slope
        n = after
    return height, slope


def sag_point(x, y, z, dx, dy, dz, vertex, r, opt):
    """Intersect a ray with an even asphere by Newton iteration on the sag."""
    k = opt.get('conic', 0)
    coeffs = opt.get('aspheric', [])
    c = 1/r if r else 0
    t = (vertex-z)/dz
    for _ in range(30):
        px, py, pz = x+t*dx, y+t*dy, z+t*dz
        h2 = px*px+py*py
        root = 1-(1+k)*c*c*h2
        if root <= 0:
            return None
        sag = c*h2/(1+math.sqrt(root)) + sum(a*h2**(i+2) for i, a in enumerate(coeffs))
        # dsag/d(h2)
        slope = c/(2*math.sqrt(root)) + sum((i+2)*a*h2**(i+1) for i, a in enumerate(coeffs))
        f = pz-vertex-sag
        df = dz - 2*slope*(px*dx+py*dy)
        step = f/df
        t -= step
        if abs(step) < 1e-12:
            px, py = x+t*dx, y+t*dy
            g = -2*slope
            nx, ny, nz = g*px, g*py, 1
            norm = math.sqrt(nx*nx+ny*ny+1)
            return t, (-nx/norm, -ny/norm, -nz/norm)
    return None


def trace(surfaces, stop, stop_radius, h, k, dx, dy, wave, image_z, heights=None, at_stop=None):
    # Begin ahead of all spherical caps. The incoming ray crosses z=0 at h,k.
    iz = -50
    length = math.sqrt(1+dx*dx+dy*dy)
    x,y,z = h+iz*dx,k+iz*dy,iz
    dx,dy,dz = dx/length,dy/length,1/length
    vertex, n = 0, 1
    weight = 1
    for j,row in enumerate(surfaces):
        r,gap,nd,abbe,clear = row[:5]
        opt = options(row)
        normal = None
        if 'conic' in opt or 'aspheric' in opt:
            hit = sag_point(x, y, z, dx, dy, dz, vertex, r, opt)
            if hit is None:
                return None
            t, normal = hit
        elif r:
            oz = z-vertex-r
            b = x*dx+y*dy+oz*dz
            disc = b*b - (x*x+y*y+oz*oz-r*r)
            if disc <= 0:
                return None
            if dz > 0:
                t = -b-math.copysign(math.sqrt(disc),r)
            else:
                # Travelling back towards the object: take the root on the
                # cap next to the vertex.
                roots = (-b-math.sqrt(disc), -b+math.sqrt(disc))
                t = min(roots, key=lambda u: abs(z+u*dz-vertex))
        else:
            t = (vertex-z)/dz
        if t < -1e-7:
            return None
        x,y,z = x+t*dx,y+t*dy,z+t*dz
        rho2 = x*x+y*y
        if heights is not None:
            heights[j] = max(heights[j], math.sqrt(rho2))
        if at_stop is not None and j == stop:
            at_stop.append((x, y))
        if clear is not None and rho2 > (min(clear,stop_radius) if j==stop else clear)**2:
            return None
        if j == stop and clear is None and rho2 > stop_radius**2:
            return None
        if opt.get('inner') and rho2 < opt['inner']**2:
            return None
        if j == stop and 'apodization' in opt:
            # Radial amplitude transmission of an apodizing element at the stop.
            weight *= math.exp(-rho2/(stop_radius*opt['apodization'])**2)
        if opt.get('mirror'):
            if normal is None:
                normal = (x/r,y/r,(z-vertex-r)/r) if r else (0,0,-1)
            dot = dx*normal[0]+dy*normal[1]+dz*normal[2]
            dx,dy,dz = dx-2*dot*normal[0],dy-2*dot*normal[1],dz-2*dot*normal[2]
            vertex += gap
            continue
        after = index(nd,abbe,wave)
        if n != after:
            if normal is None:
                normal = (x/r,y/r,(z-vertex-r)/r) if r else (0,0,-1)
            nx,ny,nz = normal
            cosine = -(dx*nx+dy*ny+dz*nz)
            if dz < 0 and cosine < 0:
                nx,ny,nz,cosine = -nx,-ny,-nz,-cosine
            ratio = n/after
            discr = 1-ratio*ratio*(1-cosine*cosine)
            if discr <= 0 or cosine <= 0:
                return None
            bend = ratio*cosine-math.sqrt(discr)
            dx,dy,dz = ratio*dx+bend*nx,ratio*dy+bend*ny,ratio*dz+bend*nz
        vertex += gap
        n = after
    travel = (image_z-z)/dz
    if weight != 1:
        return x+travel*dx,y+travel*dy,weight
    return x+travel*dx,y+travel*dy


def real_chief(rows, stop, slope, vergence, wave, rs):
    """Entrance height of the real chief ray, which crosses the centre of the
    stop. Paraxial aiming misses it in fast wide lenses, and the stop would
    then clip a stopped-down bundle."""
    free = [r[:4]+(None,)+({k:v for k,v in options(r).items() if k != 'inner'},) for r in rows]
    ah = paraxial(free,stop,1,vergence,wave)[0]
    x0 = -paraxial(free,stop,0,slope,wave)[0]/ah
    def miss(x):
        hit = []
        trace(free,stop,1e9,x,0,slope+x*vergence,0,wave,1e9,at_stop=hit)
        return hit[0][0] if hit else None
    a, fa = x0, miss(x0)
    b = x0+.01*rs
    fb = miss(b)
    for _ in range(20):
        if fa is None or fb is None or fb == fa:
            return x0
        a, fa, b = b, fb, b-fb*(b-a)/(fb-fa)
        fb = miss(b)
        if fb is not None and abs(fb) < 1e-9*rs:
            return b
    return b if fb is not None else x0


def aim_at_stop(rows, stop, slope, vergence, wave, x0, tx, ty, gain):
    """Entrance point of the ray that crosses the stop at (tx, ty), so the
    sampled bundle fills the real stop off axis as well (pupil aberration)."""
    free = [r[:4]+(None,)+({k:v for k,v in options(r).items() if k != 'inner'},) for r in rows]
    def at(x, y):
        hit = []
        trace(free,stop,1e9,x,y,slope+x*vergence,y*vergence,wave,1e9,at_stop=hit)
        return hit[0] if hit else None
    x, y = x0+tx*(1/gain if gain else 0), ty*(1/gain if gain else 0)
    for _ in range(12):
        p = at(x, y)
        if p is None:
            return x, y
        ex, ey = p[0]-tx, p[1]-ty
        if abs(ex)+abs(ey) < 1e-9*(abs(tx)+abs(ty)+1):
            break
        e = 1e-6*(abs(x)+abs(y)+1)
        px, py = at(x+e, y), at(x, y+e)
        if px is None or py is None:
            break
        a, b = (px[0]-p[0])/e, (py[0]-p[0])/e
        c, d = (px[1]-p[1])/e, (py[1]-p[1])/e
        det = a*d-b*c
        if not det:
            break
        x, y = x-(d*ex-b*ey)/det, y-(-c*ex+a*ey)/det
    return x, y


# The app's colour channels (psf::sample mixes each from the two traced
# wavelengths around it) with their shares of the luminance, and the
# frequencies, in cycles per mm, at which half() of LensSharpness.h looks for
# the MTF's fall to one half.
CHANNELS = ((630., 0.2126), (550., 0.7152), (460., 0.0722))
SHARPNESS_LIMIT = 2000
SCAN = []
_nu = 0.5
while _nu < SHARPNESS_LIMIT:
    SCAN.append(_nu)
    _nu *= 1.06
DIRECTIONS = ((1., 0.), (math.sqrt(.5), math.sqrt(.5)), (0., 1.), (-math.sqrt(.5), math.sqrt(.5)))


def best_focus(design, surfaces, free, stop, focal, v, sensor, pupil, fno=None, core_only=False):
    """Image plane where the centre of the picture is sharpest at f/`fno`
    (wide open by default), where the photographer focuses.

    Sharpest by the measure the app shows (windows/engine/LensSharpness):
    the MTF50 of the luminance, which is the red, green and blue channels'
    spots weighted 0.2126, 0.7152 and 0.0722, with the iris's diffraction.
    The plane of the tightest core of the 587.56 nm rays, the earlier rule,
    is another one: most prescriptions bring the colours to slightly
    different distances, and with spherical aberration the smallest core
    is not the highest contrast. That plane is now only the first guess.

    The atlas focuses at each aperture, as when focusing at the taking
    aperture, so the sharp area of the focus mask is the sharpest part of
    the picture; focusing wide open and then stopping down would leave the
    sharpest plane slightly behind or in front of it (focus shift).

    The result is one of a fixed ladder of planes, so the C++ tracer, whose
    cosines may differ from Python's in the last bit, picks the same one.

    With `core_only` the first guess is the answer. A soft-focus position
    is focused that way: its spot is a small core inside a wide glow, the
    MTF50 follows the glow, and the photographer focuses on the core.
    """
    fno = fno or design['apertures'][0]
    rs = abs(paraxial(surfaces,stop,1,0,WAVES[1])[0])*focal/(2*fno)
    # The axial bundle at each traced wavelength. Recording a ray at two
    # planes gives its line near the image: x, y, dx, dy and its weight.
    lines = []
    for wave in WAVES:
        ah = paraxial(surfaces,stop,1,v,wave)[0]
        x0 = real_chief(free,stop,0,v,wave,rs) if design.get('realAim') else 0
        row = []
        for u, w in pupil:
            x, y = (aim_at_stop(free,stop,0,v,wave,x0,rs*u,rs*w,ah) if design.get('realAim')
                    else (rs*u/ah, rs*w/ah))
            a = trace(surfaces,stop,rs,x,y,x*v,y*v,wave,sensor)
            b = trace(surfaces,stop,rs,x,y,x*v,y*v,wave,sensor+1)
            row.append((a[0],a[1],b[0]-a[0],b[1]-a[1],a[2] if len(a) > 2 else 1) if a and b else None)
        lines.append(row)
    green = [ray for ray in lines[1] if ray]
    if not green:
        raise ValueError('best focus: no ray reaches the image')
    def core(dz):
        # Median distance of the green rays from the on-axis point.
        dist = sorted(math.hypot(x+dx*dz, y+dy*dz) for x,y,dx,dy,_ in green)
        return dist[len(dist)//2]
    span = 0.05*focal
    lo, hi = -span, span
    for _ in range(80):
        m1, m2 = lo+(hi-lo)/3, hi-(hi-lo)/3
        lo, hi = (lo, m2) if core(m1) < core(m2) else (m1, hi)
    guess = (lo+hi)/2
    if core_only:
        return sensor+guess
    # The channels' rays, mixed tap by tap as psf::sample mixes them, each
    # ray carrying its share of the luminance.
    rays, weight = [], 0
    for colour, share in CHANNELS:
        if colour <= WAVES[0]:
            below, above, t = 0, 0, 0.
        elif colour >= WAVES[-1]:
            below, above, t = len(WAVES)-1, len(WAVES)-1, 0.
        else:
            above = next(i for i,wave in enumerate(WAVES) if wave >= colour)
            below = above-1
            t = (colour-WAVES[below])/(WAVES[above]-WAVES[below])
        mixed, mass = [], 0
        for a, b in zip(lines[below], lines[above]):
            ma, mb = ((1-t)*a[4] if a else 0), (t*b[4] if b else 0)
            m = ma+mb
            if m <= 0:
                continue
            a, b = a or b, b or a
            mixed.append(((ma*a[0]+mb*b[0])/m, (ma*a[1]+mb*b[1])/m, (ma*a[2]+mb*b[2])/m, (ma*a[3]+mb*b[3])/m, m))
            mass += m
        if mass <= 0:
            continue
        rays += [(x,y,dx,dy,share*m/mass) for x,y,dx,dy,m in mixed]
        weight += share
    masses = [ray[4] for ray in rays]
    # Diffraction at the working f-number of this focus distance.
    working = fno/(1-focal*v) if focal*v < 0.9 else fno
    cos, tau = math.cos, 2*math.pi
    def spot(dz):
        # The rays' positions along each direction at this plane, times 2 pi.
        return [[tau*((x+dx*dz)*c+(y+dy*dz)*s) for x,y,dx,dy,_ in rays] for c,s in DIRECTIONS]
    def mtf(phases, nu):
        # On the axis the spot is point-symmetric, so its transform is real.
        cut = nu*0.000588*working
        if cut >= 1:
            return 0
        total = 0
        for row in phases:
            total += abs(sum(m*cos(nu*p) for m,p in zip(masses, row)))
        return 2/math.pi*(math.acos(cut)-cut*math.sqrt(1-cut*cut))*total/(len(phases)*weight)
    def half(phases):
        # MTF50 as half() of LensSharpness.h finds it.
        below = 0
        for nu in SCAN:
            if mtf(phases, nu) <= 0.5:
                break
            below = nu
        else:
            return SHARPNESS_LIMIT
        for _ in range(6):
            mid = (below+nu)/2
            if mtf(phases, mid) > 0.5:
                below = mid
            else:
                nu = mid
        return (below+nu)/2
    def sharper(dz, than):
        # MTF50 at this plane, or None when it cannot exceed `than`: the MTF
        # is already down to half at a scanned frequency below it.
        phases = spot(dz)
        at = bisect.bisect_right(SCAN, than)-1
        if at >= 0 and mtf(phases, SCAN[at]) <= 0.5:
            return None
        return half(phases)
    # A ladder of planes over the same range around the paraxial focus as
    # the first guess: 201 planes, then two finer rounds about the best.
    step = span/100
    first = min(max(int(math.floor((guess+span)/step+0.5)), 0), 200)
    best = -span+step*first
    value = half(spot(best))
    for i in range(201):
        if i == first:
            continue
        candidate = sharper(-span+step*i, value)
        if candidate is not None and candidate > value:
            best, value = -span+step*i, candidate
    for _ in range(2):
        step = step/6
        centre = best
        for i in range(-5, 6):
            if i == 0:
                continue
            candidate = sharper(centre+step*i, value)
            if candidate is not None and candidate > value:
                best, value = centre+step*i, candidate
    return sensor+best


def auto_clear(surfaces, stop, rs, slope_max, fraction, wave, stopped=0):
    """Clear semi-diameters that pass the whole widest-aperture bundle out to
    the given fraction of the field, as a designer sizes the elements.

    Patents rarely list element diameters. Beyond that field the rims cut
    the bundle, which is the lens's mechanical vignetting (cat's eye).
    """
    open_rows = [tuple(r[:4])+(None,)+tuple(r[5:]) for r in surfaces]
    heights = [0]*len(surfaces)
    grid = [(u/8, w/8) for u in range(-8, 9) for w in range(-8, 9) if u*u+w*w <= 64]
    for step in range(0, 11):
        slope = slope_max*fraction*step/10
        ah = paraxial(open_rows, stop, 1, 0, wave)[0]
        x0 = real_chief(open_rows, stop, slope, 0, wave, rs)
        for u, w in grid:
            x, y = aim_at_stop(open_rows, stop, slope, 0, wave, x0, rs*u, rs*w, ah)
            trace(open_rows, stop, rs, x, y, slope, 0, wave, 1e9, heights)
    # Stopped down, the whole bundle reaches the corner of the frame.
    if stopped:
        ah = paraxial(open_rows, stop, 1, 0, wave)[0]
        x0 = real_chief(open_rows, stop, slope_max, 0, wave, rs)
        for u, w in grid:
            x, y = aim_at_stop(open_rows, stop, slope_max, 0, wave, x0, stopped*u, stopped*w, ah)
            trace(open_rows, stop, rs, x, y, slope_max, 0, wave, 1e9, heights)
    # The chief ray reaches the corner of the frame.
    for step in range(0, 11):
        slope = slope_max*step/10
        trace(open_rows, stop, rs, real_chief(open_rows, stop, slope, 0, wave, rs), 0, slope, 0, wave, 1e9, heights)
    return heights


COATING_REFLECTANCE = {'single': .015, 'multi': .004}


def lens_character(design, surfaces):
    """Veiling glare and colour cast from the air-glass surfaces.

    Every pair of reflecting surfaces sends a fraction R_i*R_j of the light
    back towards the sensor as an unfocused ghost; the sum is the share of
    light spread over the frame as veiling glare. Uncoated surfaces use the
    Fresnel reflectance of the glass at each wavelength, which also gives the
    small colour cast of the transmitted light. Coated surfaces use one
    reflectance for their coating generation and add no cast. Bulk absorption
    of the glass is not modelled.
    """
    coating = design['coating']
    glare, transmit = 0, []
    for wave in WAVES:
        before, reflect = 1, []
        for row in surfaces:
            if options(row).get('mirror'):
                continue
            after = index(row[2], row[3], wave)
            if (before == 1) != (after == 1):
                n = max(before, after)
                reflect.append(COATING_REFLECTANCE.get(coating, ((n-1)/(n+1))**2))
            before = after
        if wave == WAVES[1]:
            glare = sum(a*b for i,a in enumerate(reflect) for b in reflect[i+1:])
        transmit.append(math.prod(1-r for r in reflect))
    cast = [round(t/transmit[1], 5) for t in (transmit[2], transmit[1], transmit[0])]
    return round(glare, 5), cast


def axial_gate(design, lost, taps):
    """The whole axial bundle must reach the image at the widest aperture.

    A ray lost there means the prescription does not reach its stated speed:
    a transcription error, or a patent example slower than its claim. The
    lens is then refused, unless designs.json declares the reach it measures
    (axialLimit: the f-number and why the lens keeps its name)."""
    widest = design['apertures'][0]
    declared = design.get('axialLimit')
    # A rim ray the clear diameters clip is rounding (a patent states its
    # speed to two digits): up to 2 % slower passes.
    reach = widest/min(lost) if lost else widest
    if reach <= widest*1.02:
        if declared:
            raise ValueError(f"{design['name']}: declares axialLimit but reaches f/{reach:.2f} on the axis")
        return
    message = (f"{design['name']}: at f/{widest} some axial rays (green) miss the image; "
               f"the prescription reaches about f/{reach:.2f} on the axis")
    if not declared:
        raise ValueError(message+'. Check it against the patent, or declare axialLimit {fNumber, reason}.')
    if not str(declared.get('reason', '')).strip() or abs(declared['fNumber']/reach-1) > .05:
        raise ValueError(message+f"; declared axialLimit f/{declared.get('fNumber')} needs a reason and must lie within 5 %.")


def generate(design):
    scale = design['scale']
    surfaces = [(r[0]*scale,r[1]*scale)+tuple(r[2:5])+tuple(r[5:]) for r in design['surfaces']]
    stop = design['stop']
    taps = design.get('taps', TAPS)
    fields = design.get('field', FIELDS)
    defocus = design.get('signedDefocus', DEFOCUS)
    focus = design.get('focusM', FOCUS)
    vertex = sum(row[1] for row in surfaces)
    a,c = paraxial(surfaces,len(surfaces),1,0,WAVES[1])
    focal, bfl = -1/c,-a/c
    if abs(focal/design['focalMm']-1) > design.get('nominalFocalTolerance', .005):
        raise ValueError(f'Unexpected paraxial focal length {focal}')
    if 'backFocalMm' in design and abs(bfl/design['backFocalMm']-1) > .006:
        raise ValueError(f'Unexpected back focal length {bfl}')
    if any(row[4] is None for row in surfaces):
        rs = abs(paraxial(surfaces,stop,1,0,WAVES[1])[0])*focal/(2*design['apertures'][0])
        heights = auto_clear(surfaces, stop, rs, math.tan(math.radians(design['fieldDegrees'])),
                             design['clearField'], WAVES[1],
                             rs*design['apertures'][0]/design.get('clearStopF', 8))
        surfaces = [r[:4]+((heights[j]*1.0001 if r[4] is None else r[4]),)+r[5:] for j,r in enumerate(surfaces)]
        # A rim that blocks the centre (secondary mirror, hole in the primary)
        # takes its size from the surface that sets it.
        surfaces = [r[:5]+(dict(options(r), inner=surfaces[options(r)['innerFrom']][4]),)
                    if 'innerFrom' in options(r) else r for r in surfaces]
    # The chief ray sets the shared origin; a central obstruction must not
    # block it.
    unobstructed = [r[:5]+({k:v for k,v in options(r).items() if k != 'inner'},) if len(r) > 5 else r
                    for r in surfaces]
    raw, support, least = [], 0, taps
    # The prescription gate: pupil radii of axial rays the widest aperture
    # loses before the image (a central obstruction aside), per traced node.
    lost = []
    # Profiles with character data keep only the blur in the PSF: distortion
    # and lateral colour are read from the chief rays and applied as a warp.
    centred, rim = 'coating' in design, []
    # Fixed antipodal pupil labels retain correspondence between all nodes.
    pupil = []
    for i in range(taps//2):
        r = math.sqrt((i+.5)/(taps//2))
        t = i*math.pi*(3-math.sqrt(5))
        x,y = r*math.cos(t),r*math.sin(t)
        pupil.extend([(x,y),(-x,-y)])
    # A variable air space (the Varisoft's soft-focus ring) adds an atlas
    # axis: each ring position is traced with its own spacing, focal length
    # and focus; the clear diameters (mechanical) stay those found above.
    soft = design.get('softFocus')
    variants = soft['thicknesses'] if soft else [None]
    base_surfaces, base_unobstructed = surfaces, unobstructed
    for thickness in variants:
        if thickness is None:
            surfaces, unobstructed = base_surfaces, base_unobstructed
        else:
            def spaced(rows):
                return [r[:1]+(thickness*scale,)+r[2:] if j == soft['surface'] else r for j,r in enumerate(rows)]
            surfaces, unobstructed = spaced(base_surfaces), spaced(base_unobstructed)
        free = surfaces
        vertex = sum(row[1] for row in surfaces)
        a,c = paraxial(surfaces,len(surfaces),1,0,WAVES[1])
        focal = -1/c
        for distance in focus:
            v = 1/(1000*distance)
            hp,sp = paraxial(surfaces,len(surfaces),1,v,WAVES[1])
            paraxialSensor = vertex-hp/sp
            for fno in design['apertures']:
                sensor = paraxialSensor
                if design.get('bestFocus'):
                    sensor = best_focus(design, surfaces, free, stop, focal, v, paraxialSensor, pupil, fno,
                                        bool(soft) and soft['values'][variants.index(thickness)] > 0)
                astop = paraxial(surfaces,stop,1,0,WAVES[1])[0]
                rs = abs(astop)*focal/(2*fno)
                for field in fields:
                    slope = math.tan(math.radians(design['fieldDegrees']*field))
                    for signed in defocus:
                        vergence = (1+signed)*v
                        shift = {}
                        def aim(u,w,wave,rows=surfaces):
                            ah = paraxial(rows,stop,1,vergence,wave)[0]
                            offset = paraxial(rows,stop,0,slope,wave)[0]
                            if design.get('realAim'):
                                if wave not in shift:
                                    shift[wave] = real_chief(free,stop,slope,vergence,wave,rs)
                                x,y = aim_at_stop(free,stop,slope,vergence,wave,shift[wave],
                                                  rs*u,rs*w,ah)
                            else:
                                x,y = (rs*u-offset)/ah,rs*w/ah
                            return trace(rows,stop,rs,x,y,slope+x*vergence,y*vergence,wave,sensor)
                        chief = aim(0,0,WAVES[1],unobstructed)
                        if chief is None:
                            raise ValueError('Green chief ray misses the sensor')
                        chiefs = {wave: aim(0,0,wave,unobstructed) or chief for wave in WAVES}
                        if centred and signed == 0 and fno == design['apertures'][0] and distance == focus[-1] and thickness == variants[-1]:
                            rim.append([chiefs[wave][0] for wave in WAVES])
                        for wave in WAVES:
                            if centred:
                                # Lateral colour moves to the warp; each
                                # wavelength's PSF sits on its own chief ray.
                                chief = chiefs[wave]
                            live = 0
                            # at the prescription's own spacing: the clear diameters are sized
                            # for it, and a soft-focus ring's other positions may clip the rim
                            gate = (fno == design['apertures'][0] and field == 0 and signed == 0 and wave == WAVES[1] and
                                    (thickness is None or thickness == design['surfaces'][soft['surface']][1]))
                            for u,w in pupil:
                                point = aim(u,w,wave)
                                if point is None:
                                    raw.append((0,0,0))
                                    # a ray the central obstruction alone blocks is no loss
                                    if gate and aim(u,w,wave,unobstructed) is None:
                                        lost.append(math.hypot(u,w))
                                    continue
                                x,y = point[0]-chief[0],point[1]-chief[1]
                                support = max(support, math.hypot(x,y))
                                raw.append((x,y,point[2] if len(point) > 2 else 1))
                                live += 1
                            least = min(least,live)
    axial_gate(design, lost, taps)
    if 'minRays' in design and design['minRays'] < taps//4 and not str(design.get('minRaysReason', '')).strip():
        raise ValueError(f"{design['name']}: minRays below {taps//4} needs a minRaysReason")
    if least < design.get('minRays', taps//4) or support <= 0:
        raise ValueError(f"{design['name']}: insufficient pupil coverage ({least}/{taps})")
    packed = b''.join(struct.pack('<hhH',round(32767*x/support),round(32767*y/support),
                                  round(65535*w/taps)) for x,y,w in raw)
    profile = dict(format='flx-psf-atlas',version=1,name=design['name'],category=design['category'],
                source=design['source'],attribution=design['attribution'],license='GPL-3.0-only (FLX-generated atlas)',
                assumptions=design['assumptions'],opticalDesign=design,fieldDegrees=design['fieldDegrees'],
                focalLengthMm=round(focal,8),backFocalMm=round(bfl,8),supportMm=round(support,8),field=fields,signedDefocus=defocus,
                aperture=design['apertures'],focusM=focus,wavelengthNm=WAVES,taps=taps,
                **({'softFocus':soft['values']} if soft else {}),
                minRays=least,payloadSha256=hashlib.sha256(packed).hexdigest(),
                payload=base64.b64encode(packed).decode())
    if 'description' in design:
        profile['description'] = design['description']
    if centred:
        # Ideal image height grows with tan(field angle); the real green chief
        # at a small angle fixes the scale, including finite focus.
        slope = math.tan(math.radians(design['fieldDegrees']*1e-3))
        v = 1/(1000*focus[-1])
        hp,sp = paraxial(surfaces,len(surfaces),1,v,WAVES[1])
        sensor = vertex-hp/sp
        if design.get('bestFocus'):
            sensor = best_focus(design, surfaces, free, stop, focal, v, sensor, pupil,
                                core_only=bool(soft) and soft['values'][-1] > 0)
        rs = abs(paraxial(surfaces,stop,1,0,WAVES[1])[0])*focal/(2*design['apertures'][0])
        if design.get('realAim'):
            x0 = real_chief(free,stop,slope,v,WAVES[1],rs)
        else:
            x0 = -paraxial(unobstructed,stop,0,slope,WAVES[1])[0]/paraxial(unobstructed,stop,1,v,WAVES[1])[0]
        small = trace(unobstructed,stop,rs,x0,0,slope+x0*v,0,WAVES[1],sensor)[0]
        scale = small/slope
        diagonal = scale*math.tan(math.radians(design['fieldDegrees']))
        glare, cast = lens_character(design, surfaces)
        profile['character'] = dict(
            distortion=[0 if not f else round(r[1]/(scale*math.tan(math.radians(design['fieldDegrees']*f)))-1,6)
                        for f,r in zip(fields,rim)],
            lateralColour=[[round((r[2]-r[1])/diagonal,7), round((r[0]-r[1])/diagonal,7)] for r in rim],
            veilingGlare=glare, colourCast=cast, coating=design['coating'],
            pupil=dict(design['pupil'], **({'obstruction': round(options(surfaces[0])['inner']/surfaces[0][4], 4)}
                                          if options(surfaces[0]).get('inner') else {})),
            method='Distortion and lateral colour (red, blue) from real chief rays at the widest aperture and farthest focus, '
                   'as fractions of the ideal image height and of the half diagonal; veiling glare and colour cast from '
                   'the reflectances of the air-glass surfaces (see docs/optical-profiles.md).')
    if 'clearField' in design:
        profile['clearSemiDiametersMm'] = [round(r[4],4) for r in surfaces]
    return profile


MANIFEST = HERE/'atlas-manifest.json'


def main():
    """The atlases of the look models and fitted pupils (basis.py) ship with
    the app and stay files in windows/engine/data/lens-profiles. The traced
    lenses of designs.json ship as prescriptions; the app traces them. For
    them only the SHA-256 of the expected atlas is kept, in
    atlas-manifest.json, which flxlens-trace --check also reads."""
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--designs',type=Path,default=HERE/'designs.json')
    parser.add_argument('--profiles',type=Path,default=HERE.parent.parent/'windows/engine/data/lens-profiles',
                        help='the shipped atlases (basis.py)')
    parser.add_argument('--output',type=Path,help='also write every atlas, traced ones included, to this directory')
    parser.add_argument('--check',action='store_true',help='verify the shipped atlases byte for byte and the traced ones by the manifest')
    parser.add_argument('ids',nargs='*',help='only these designs (default all)')
    args=parser.parse_args()
    own = args.designs.resolve() == (HERE/'designs.json').resolve()
    designs = json.loads(args.designs.read_text(encoding='utf8'))
    manifest = json.loads(MANIFEST.read_text(encoding='utf8')) if MANIFEST.exists() else {}
    candidates = ((key, generate(design), True) for key,design in designs.items() if not args.ids or key in args.ids)
    if own:
        from itertools import chain
        candidates = chain(candidates, ((m.key, generate_family(m), False) for m in FAMILIES if not args.ids or m.key in args.ids),
                           ((key or m.key, generate_family(m, meta), False) for m,key,meta in RELEASES
                            if not args.ids or (key or m.key) in args.ids))
    if args.output:
        args.output.mkdir(parents=True,exist_ok=True)
    failures = []
    for key,profile,traced in candidates:
        if not re.fullmatch(r'[a-z0-9-]{1,60}',key):
            raise ValueError('Invalid design ID')
        encoded=(json.dumps(profile,ensure_ascii=False,separators=(',',':'))+'\n').encode()
        digest=hashlib.sha256(encoded).hexdigest()
        dest=args.profiles/(key+'.flxpsf')
        if args.check:
            if traced and own and manifest.get(key) != digest:
                failures.append(f'{key}: SHA-256 {digest} differs from atlas-manifest.json ({manifest.get(key)})')
            elif not traced and dest.read_bytes()!=encoded:
                failures.append(f'Non-reproducible profile: {dest}')
        elif traced:
            if own:
                manifest[key] = digest
        else:
            dest.write_bytes(encoded)
        if args.output:
            (args.output/(key+'.flxpsf')).write_bytes(encoded)
        print(f"{key}: {profile['focalLengthMm']:.4f} mm, support {profile['supportMm']:.4f} mm, sha256 {digest[:12]}")
    if own and not args.check:
        if not args.ids:
            manifest = {k: v for k, v in manifest.items() if k in designs}
        MANIFEST.write_text(json.dumps(dict(sorted(manifest.items())),indent=1)+'\n',encoding='utf8')
    if failures:
        raise SystemExit('\n'.join(failures))


if __name__ == '__main__':
    main()
