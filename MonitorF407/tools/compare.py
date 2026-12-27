"""Compute mean absolute error and signed-error sample variance for paired records."""
from pathlib import Path
import argparse, csv, statistics, math

def evaluate(filename):
    valid = []
    with filename.open(encoding="utf-8-sig",newline="") as f:
        for row in csv.DictReader(f):
            cols = [row[k].strip() for k in ("hr_board","hr_ref","spo2_board","spo2_ref")]
            if not any(cols):
                continue
            if not all(cols): raise ValueError(f"第 {row['id']} 组不完整")
            h,hr,s,sr = map(float,cols)
            if not all(math.isfinite(v) and v>0 for v in (h,hr,s,sr)) or max(s,sr)>100:
                raise ValueError(f"第 {row['id']} 组有无效读数")
            valid.append((h-hr,s-sr))
    if not valid:
        print("尚无配对实测记录，未计算误差。")
        return
    print(f"有效配对 {len(valid)} / 20 组。差值按底板读数减参考读数计算。")
    for name,d in zip(("HR (bpm)","SpO2 (百分点)"),zip(*valid)):
        print(name,"MAE",round(statistics.mean(map(abs,d)),3),"平均偏差",round(statistics.mean(d),3),
              "误差样本方差",round(statistics.variance(d),3) if len(d)>1 else "至少需 2 组")

if __name__=="__main__":
    ap=argparse.ArgumentParser()
    ap.add_argument("csv",nargs="?",type=Path,default=Path(__file__).resolve().parent/"pairs.csv")
    evaluate(ap.parse_args().csv)
