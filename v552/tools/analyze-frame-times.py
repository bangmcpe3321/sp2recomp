"""Summarize a bounded renderer capture; timings include loading and menus unless filtered."""
import argparse,csv,json,math
from pathlib import Path

def summarize(rows):
    intervals=sorted(float(row['interval_ms']) for row in rows)
    count=len(intervals)
    if not count:return {'intervals':0}
    percentile=lambda p:intervals[max(0,math.ceil(count*p)-1)]
    average=lambda key:sum(float(row[key]) for row in rows)/count
    return {'intervals':count,'first_frame':int(rows[0]['frame']),'last_frame':int(rows[-1]['frame']),
        'captured_seconds':sum(intervals)/1000,'average_fps':count*1000/sum(intervals),
        'mean_frame_ms':sum(intervals)/count,'p95_frame_ms':percentile(.95),'p99_frame_ms':percentile(.99),
        'worst_frame_ms':intervals[-1],'intervals_over_50ms':sum(x>50 for x in intervals),
        'intervals_over_250ms':sum(x>250 for x in intervals),'host_replay_ms':average('replay_ms'),
        'host_fence_wait_ms':average('fence_ms'),'host_encode_ms':average('encode_ms'),
        'pipeline_builds':sum(int(row['pipeline_count']) for row in rows),'pipeline_build_ms':sum(float(row['pipeline_ms']) for row in rows)}

def analyze(path,start=None,end=None):
    with Path(path).open(newline='',encoding='utf-8-sig') as stream:rows=list(csv.DictReader(stream))
    selected=[]
    for row in rows:
        frame=int(row['frame']);value=float(row['interval_ms'])
        if not math.isfinite(value) or value<=0:raise ValueError('Capture contains an invalid/nonpositive frame interval')
        if (start is None or frame>=start) and (end is None or frame<=end):selected.append(row)
    return {'capture':str(Path(path).resolve()),'notes':[
        'Includes loading, menus, focus changes and cutscenes unless frame bounds select gameplay.',
        'Requested presentation intervals are separated below; interval 2 is not a 60 FPS workload.',
        'Fence wait and CPU replay are host elapsed time, not GPU execution timestamps.',
        'Only the latest retained intervals are present after the recorder fills.'],
        'overall':summarize(selected),'by_requested_interval':{str(i):summarize([r for r in selected if int(r['requested_interval'])==i]) for i in sorted({int(r['requested_interval']) for r in selected})},
        'windows_of_300_intervals':[summarize(selected[i:i+300]) for i in range(0,len(selected),300)]}

if __name__=='__main__':
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('csv');parser.add_argument('--start-frame',type=int);parser.add_argument('--end-frame',type=int)
    args=parser.parse_args()
    print(json.dumps(analyze(args.csv,args.start_frame,args.end_frame),indent=2))
