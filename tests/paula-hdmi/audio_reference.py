# MPL-2.0. Independent analytical signal and FFT helpers for host tests.
import cmath
import math
RATE = 48000

def rounded(area, duration):
    # Python // floors negatives; spell out the firmware's symmetric rounding.
    return (abs(area)+duration//2)//duration * (-1 if area < 0 else 1)

def average(start, end, first, period, level):
    # Independent analytical overlap of the ZOH steps with this frame interval.
    area, at = 0, start
    while at < end:
        edge = first if at < first else first + ((at-first)//period+1)*period
        stop = min(end,edge)
        area += level(at)*(stop-at)
        at = stop
    return rounded(area,end-start)

def fft(values):
    n = len(values)
    a = [complex(v) for v in values]
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j ^= bit
        if i < j: a[i], a[j] = a[j], a[i]
    size = 2
    while size <= n:
        w0 = cmath.exp(-2j * math.pi / size)
        for start in range(0, n, size):
            w = 1
            for k in range(size // 2):
                x, y = a[start+k], w*a[start+k+size//2]
                a[start+k], a[start+k+size//2] = x+y, x-y
                w *= w0
        size *= 2
    return a

def peak(values):
    avg = sum(values) / len(values)
    window = [(v-avg) * (0.5-0.5*math.cos(2*math.pi*i/(len(values)-1))) for i, v in enumerate(values)]
    spectrum = fft(window)
    k = max(range(2, len(values)//2), key=lambda k: abs(spectrum[k]))
    return k, k * RATE / len(values)

def filter_coefficients():
    # Derive from physical/design parameters, not firmware constants.
    scale, fs = 1<<30, 48000
    fc = 1/(2*math.pi*680*6800e-12)
    pole = math.exp(-2*math.pi*fc/fs)
    w = 2*math.pi*20000/fs
    product = ((1-pole)**2 - (1+pole*pole-2*pole*math.cos(w))/(1+(20000/fc)**2))/(2*(1-math.cos(w)))
    b0 = ((1-pole)+math.sqrt((1-pole)**2-4*product))/2
    b1 = round((1-pole-b0)*scale); p = round(pole*scale)
    fixed = (scale-b1-p,b1,p)
    k = math.tan(math.pi*3300/fs); den = 1+math.sqrt(2)*k+k*k
    led = tuple(round(v*scale) for v in (k*k/den,2*k*k/den,k*k/den,2*(k*k-1)/den,(1-math.sqrt(2)*k+k*k)/den))
    return fixed,led

def filtered_reference(samples, enabled=None):
    fixed,led = filter_coefficients()
    b0,b1,p = fixed; c0,c1,c2,a1,a2 = led
    xp=yp=x1=x2=y1=y2=0
    result=[]
    for i,raw in enumerate(samples):
        x=raw*4096
        y=rounded(b0*x+b1*xp+p*yp,1<<30); xp,yp=x,y
        z=rounded(c0*y+c1*x1+c2*x2-a1*y1-a2*y2,1<<30)
        x1,x2,y1,y2=y,x1,z,y1
        value=rounded(z if enabled and enabled[i] else y,4096)
        result.append(max(-32768,min(32767,value)))
    return result
