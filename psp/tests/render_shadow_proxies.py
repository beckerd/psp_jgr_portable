"""Render the shadow_proxy.c authored-pose dump as paired ground footprints.

The filled triangles are the actual emitted light-facing caps, projected
onto a flat receiver along the same light as the C probe. No hull fitting or
smoothing is applied by the visualizer.
"""
import argparse
import json
from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

NAMES=['Mew','Garam','Combo','Tab','Beat','Goji','Gum','Piranha','Cube','Pots','Slate','Love Shocker','Noise Tank','Poison Jam','Poison Jam 2','Yo-Yo']

def triangles(record):
    for piece in record['pieces']:
        points=[(x-y*.31/-.91,z+300-y*.27/-.91) for x,y,z in piece['vertices']]
        for face in piece['triangles']:
            yield [points[k] for k in face]

def main():
    ap=argparse.ArgumentParser(description=__doc__)
    ap.add_argument('dump',type=Path);ap.add_argument('output',type=Path)
    args=ap.parse_args();records=json.loads(args.dump.read_text())
    by={(r['model'],r['pose'],r['source']):r for r in records}
    width,cell_w,cell_h=1320,320,132
    image=Image.new('RGB',(width,80+16*cell_h),'#f4f6f8');draw=ImageDraw.Draw(image)
    try:
        font=ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc',13)
        title=ImageFont.truetype('/System/Library/Fonts/Helvetica.ttc',20)
    except OSError:font=title=ImageFont.load_default()
    draw.text((18,12),'All 16 characters · four authored animated poses',fill='#17202c',font=title)
    draw.text((18,42),'Actual emitted shadow caps on a flat receiver. Each pair: source (gray) / reduced proxy (blue). Same scale within each pair.',fill='#374151',font=font)
    metrics=[]
    for model in range(16):
        for pose in range(4):
            old,new=by[model,pose,1],by[model,pose,0]
            shapes=[list(triangles(old)),list(triangles(new))]
            points=[p for shape in shapes for tri in shape for p in tri]
            lo=[min(p[a] for p in points) for a in (0,1)];hi=[max(p[a] for p in points) for a in (0,1)]
            scale=min(135/max(hi[0]-lo[0],.01),94/max(hi[1]-lo[1],.01))
            x,y=18+pose*cell_w,80+model*cell_h
            draw.text((x,y),f'{NAMES[model]} · clip {new["motion"]}, frame {new["frame"]:.1f}',fill='#17202c',font=font)
            masks=[]
            for kind,shape in enumerate(shapes):
                mask=Image.new('1',(150,104));md=ImageDraw.Draw(mask)
                for tri in shape:
                    md.polygon([(7+(p[0]-lo[0])*scale,5+(p[1]-lo[1])*scale) for p in tri],fill=1)
                image.paste('#5c6672' if kind==0 else '#2673ad',(x+kind*155,y+23),mask)
                masks.append(mask)
            a,b=[set(i for i,v in enumerate(mask.getdata()) if v) for mask in masks]
            metrics.append({'model':model,'pose':pose,'source_pieces':len(old['pieces']),'proxy_pieces':len(new['pieces']),
                            'ground_mask_iou':len(a&b)/len(a|b) if a|b else 1})
    args.output.parent.mkdir(parents=True,exist_ok=True);image.save(args.output)
    args.output.with_suffix('.json').write_text(json.dumps(metrics,indent=2)+'\n')
    print(f'{args.output}: {len(metrics)} authored pose pairs; footprint IoU range {min(m["ground_mask_iou"] for m in metrics):.3f}–{max(m["ground_mask_iou"] for m in metrics):.3f}')
if __name__=='__main__':main()
