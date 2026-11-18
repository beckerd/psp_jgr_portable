"""Small indexed pages for distant surfaces; all work runs on the computer."""
import hashlib
import math
import numpy as np
from PIL import Image

class Atlas:
    def __init__(self,exact_colors=True):
        self.pages=[];self.free=[];self.used=[];self.cache={};self.colors=[];self.exact_colors=exact_colors
    def add(self,image):
        image=image.convert('RGBA');w,h=image.size
        assert 0<w<=256 and 0<h<=256
        key=(image.size,hashlib.sha256(image.tobytes()).digest())
        if key in self.cache:return self.cache[key]
        colors=set(image.getdata());assert not self.exact_colors or len(colors)<=256
        choices=[]
        for p,free in enumerate(self.free):
            if self.exact_colors and len(colors|self.colors[p])>256:continue
            for j,(x,y,ww,hh) in enumerate(free):
                if w<=ww and h<=hh:choices.append((ww*hh-w*h,p,j))
        if choices:_,p,j=min(choices)
        else:
            p=len(self.pages);j=0;self.pages.append(Image.new('RGBA',(256,256),next(iter(colors))));self.free.append([(0,0,256,256)]);self.used.append([0,0]);self.colors.append(set())
        self.colors[p]|=colors
        x,y,ww,hh=self.free[p].pop(j)
        if ww>w:self.free[p].append((x+w,y,ww-w,h))
        if hh>h:self.free[p].append((x,y+h,ww,hh-h))
        self.pages[p].paste(image,(x,y));self.used[p][0]=max(self.used[p][0],x+w);self.used[p][1]=max(self.used[p][1],y+h)
        self.cache[key]=(p,x,y,w,h);return self.cache[key]
    def finish(self):
        images=[]
        for image,(w,h) in zip(self.pages,self.used):
            width=max(16,2**math.ceil(math.log2(w)));height=max(8,2**math.ceil(math.log2(h)))
            images.append(image.crop((0,0,width,height)))
        return images


def crop_texture(image,uv,max_size=252,clamp_mask=0):
    """Repack a used region, including repeated UVs, with a two-pixel gutter.

    Small source regions retain their resolution. Only an individually oversized
    distant panel is reduced; the original sheet and nearby model stay intact.
    """
    h,w=image.shape[:2];uv=np.asarray(uv);lo=np.floor(uv.min(axis=0)*[w,h]).astype(int)-1
    hi=np.ceil(uv.max(axis=0)*[w,h]).astype(int)+1;hi=np.maximum(hi,lo+2);size=hi-lo
    # Some trim repeats one tiny source image dozens of times. Sample those
    # rectangles directly at the far resolution instead of huge temporaries.
    scale=min(1.,max_size/max(size));out=np.maximum(2,np.rint(size*scale).astype(int))
    if max(size)<=2048:
        x=np.arange(lo[0],hi[0]);y=np.arange(lo[1],hi[1])
        x=x.clip(0,w-1) if clamp_mask&2 else x%w
        y=y.clip(0,h-1) if clamp_mask&1 else y%h
        picture=Image.fromarray(np.uint8(image[y[:,None],x[None,:]]),'RGBA')
        if tuple(out)!=picture.size:picture=picture.resize(tuple(out),Image.Resampling.LANCZOS)
    else:
        from grind_far_surfaces import sampler
        x=(lo[0]+(np.arange(out[0])+.5)*size[0]/out[0])/w
        y=(lo[1]+(np.arange(out[1])+.5)*size[1]/out[1])/h
        xx,yy=np.meshgrid(x,y);q=sampler(image,np.stack((xx.ravel(),yy.ravel()),axis=1),clamp_mask).reshape(out[1],out[0],4)
        picture=Image.fromarray(np.uint8(np.clip(np.rint(q),0,255)),'RGBA')
    picture=Image.fromarray(np.pad(np.asarray(picture),((2,2),(2,2),(0,0)),mode='edge'),'RGBA')
    mapped=(uv*[w,h]-lo)*out/size+2
    return picture,mapped,dict(source_region=size.tolist(),prepared_region=out.tolist(),resized=scale<1)


def indexed(image):
    rgba=np.asarray(image.convert('RGBA'));h,w=rgba.shape[:2]
    unique,inv=np.unique(rgba.reshape(-1,4),axis=0,return_inverse=True)
    if len(unique)<=256:
        palette=np.zeros((256,4),np.uint8);palette[:len(unique)]=unique;indices=inv.reshape(h,w).astype(np.uint8)
    else:
        q=image.convert('RGBA').quantize(colors=256,method=Image.Quantize.FASTOCTREE,dither=Image.Dither.NONE)
        palette=np.array(q.getpalette('RGBA'),np.uint8).reshape(-1,4)
        if len(palette)<256:palette=np.pad(palette,((0,256-len(palette)),(0,0)))
        indices=np.asarray(q)
    decoded=palette[indices];error=np.abs(decoded.astype(float)-rgba)
    y,x=np.mgrid[:h,:w];at=(y//8)*w*8+(x//16)*128+(y%8)*16+x%16
    swizzled=np.empty(w*h,np.uint8);swizzled[at]=indices
    return palette.tobytes()+swizzled.tobytes(),dict(width=w,height=h,colors=len(unique),mean_error=float(error.mean()),p99_error=float(np.percentile(error,99)),max_alpha_error=int(error[:,:,3].max()))
