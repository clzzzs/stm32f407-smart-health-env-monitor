#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""身体日记 · OneNET 真实数据后端

功能：
1. 使用 OneNET AIoT 平台「物模型 / 设备属性最新数据查询」HTTP API，每约 2 秒查询一次
   填写设备名 的属性（含 4 个控制决策属性 is_night / alarm_level / scene_id /
   target_temp；旧固件不上报时保持为空并标记待上报，绝不补造默认值）；鉴权使用
   产品级安全鉴权（产品 AccessKey 仅存于本机 onenet_config.json，不写入网页、不打印、
   不返回给前端）。
2. SQLite 保存真实采样与状态变化；按属性时间戳（设备上报时间）去重，模拟数据不会写入。
3. 本地 HTTP 服务：托管 dashboard/ 静态页面，并提供 /api/state、/api/history、
   /api/events、/api/health。

用法：
    python onenet_server.py            启动后端与看板（默认 127.0.0.1:8123）
    python onenet_server.py --once     只查询一次并打印脱敏摘要（排查用）
"""
from __future__ import annotations

import argparse
import base64
import hashlib
import hmac
import json
import mimetypes
import os
import socket
import sqlite3
import sys
import threading
import time
import urllib.error
import urllib.parse
import urllib.request
import webbrowser
from http.server import SimpleHTTPRequestHandler, ThreadingHTTPServer

BASE_DIR = os.path.dirname(os.path.abspath(__file__))
DEFAULT_CONFIG = os.path.join(BASE_DIR, "onenet_config.json")
DASHBOARD_DIR = os.path.join(BASE_DIR, "dashboard")
DEFAULT_DB = os.path.join(BASE_DIR, "data", "onenet_history.sqlite3")

REQUIRED_IDENTIFIERS = (
    "heart_rate", "spo2", "temperature", "humidity",
    "finger_present", "hr_valid", "spo2_valid", "dht_valid",
    "illuminance", "lux_valid",
)
FLAG_FIELDS = ("finger_present", "hr_valid", "spo2_valid", "dht_valid", "light_valid")
METRIC_FIELDS = ("hr", "spo2", "temp", "humi", "light")
METRIC_LABELS = {
    "hr": "heart_rate", "spo2": "spo2", "temp": "temperature",
    "humi": "humidity", "light": "illuminance",
}
METRIC_GATES = {
    "hr": ("finger_present", "hr_valid"),
    "spo2": ("finger_present", "spo2_valid"),
    "temp": ("dht_valid",), "humi": ("dht_valid",), "light": ("light_valid",),
}
METRIC_RANGES = {
    "hr": (20, 250), "spo2": (50, 100), "temp": (-40, 85),
    "humi": (0, 100), "light": (0, 65535),
}
# 控制算法（同学 B control.c）输出的四项控制决策；只读取设备真实上报，不补默认值。
CONTROL_FIELDS = ("is_night", "alarm_level", "scene_id", "target_temp")
CONTROL_RANGES = {
    "alarm_level": (0, 2),
    "scene_id": (1, 6),
    "target_temp": (0.0, 50.0),
}
CONTROL_FRESH_MS = 6000


# --------------------------------------------------------------------------
# 配置与鉴权
# --------------------------------------------------------------------------
def load_config(path: str) -> dict:
    with open(path, "r", encoding="utf-8") as f:
        cfg = json.load(f)
    env_key = os.environ.get("ONENET_ACCESS_KEY")
    if env_key:
        cfg["access_key"] = env_key.strip()
    if not cfg.get("access_key") or "填" in str(cfg.get("access_key")):
        raise SystemExit("配置缺少 access_key：请填写 onenet_config.json 中的 access_key（或设置环境变量 ONENET_ACCESS_KEY）")
    defaults = {
        "product_id": "填写产品ID",
        "device_name": "填写设备名",
        "api_base": "https://iot-api.heclouds.com",
        "auth_version": "2022-05-01",
        "auth_method": "sha1",
        "poll_interval_s": 2.0,
        "request_timeout_s": 6.0,
        "http_host": "127.0.0.1",
        "http_port": 8123,
        "stale_after_s": 6.0,
        "offline_after_s": 10.0,
        "hold_after_s": 10.0,
        "gap_after_s": 6.0,
        "history_limit": 300,
        "db_path": "data/onenet_history.sqlite3",
    }
    for k, v in defaults.items():
        cfg.setdefault(k, v)
    return cfg


class AuthSigner:
    """产品级安全鉴权 token 生成器；token 只保存在内存，不输出。"""

    def __init__(self, cfg: dict):
        self._cfg = cfg
        self._lock = threading.Lock()
        self._token = None
        self._refresh_at = 0.0

    def token(self) -> str:
        now = time.time()
        with self._lock:
            if self._token is not None and now < self._refresh_at:
                return self._token
            version = str(self._cfg["auth_version"])
            method = str(self._cfg["auth_method"])
            res = "products/%s" % self._cfg["product_id"]
            et = str(int(now) + 7 * 24 * 3600)
            string_to_sign = "\n".join([et, method, res, version])
            try:
                key = base64.b64decode(self._cfg["access_key"])
            except Exception as exc:
                raise RuntimeError("access_key 不是合法的 Base64") from exc
            digestmod = getattr(hashlib, method)
            sign = base64.b64encode(
                hmac.new(key, string_to_sign.encode("utf-8"), digestmod).digest()
            ).decode("ascii")
            self._token = (
                "version=%s&res=%s&et=%s&method=%s&sign=%s"
                % (
                    version,
                    urllib.parse.quote(res, safe=""),
                    et,
                    method,
                    urllib.parse.quote(sign, safe=""),
                )
            )
            self._refresh_at = now + 6 * 24 * 3600
            return self._token


class ApiError(Exception):
    pass


def fetch_properties(cfg: dict, token: str) -> list:
    query = urllib.parse.urlencode({
        "product_id": cfg["product_id"],
        "device_name": cfg["device_name"],
    })
    url = "%s/thingmodel/query-device-property?%s" % (
        str(cfg["api_base"]).rstrip("/"), query
    )
    req = urllib.request.Request(
        url,
        headers={
            "authorization": token,
            "Accept": "application/json",
            "User-Agent": "body-diary-onenet-server/1.0",
        },
        method="GET",
    )
    with urllib.request.urlopen(req, timeout=float(cfg["request_timeout_s"])) as resp:
        raw = resp.read(1024 * 1024)
    try:
        payload = json.loads(raw.decode("utf-8"))
    except Exception as exc:
        raise ApiError("OneNET 返回内容不是合法 JSON") from exc
    if not isinstance(payload, dict):
        raise ApiError("OneNET 返回结构异常")
    code = payload.get("code")
    if code != 0:
        msg = str(payload.get("msg") or "")[:120]
        raise ApiError("OneNET 接口返回 code=%s %s" % (code, msg))
    data = payload.get("data")
    if isinstance(data, dict) and isinstance(data.get("list"), list):
        data = data["list"]
    if isinstance(data, dict):
        # 兼容部分返回结构：{"list":[...]} 或 {"things":[...]}
        for key in ("list", "things", "properties"):
            if isinstance(data.get(key), list):
                data = data[key]
                break
    if not isinstance(data, list):
        data = []
    return data


def describe_error(exc: Exception) -> str:
    if isinstance(exc, ApiError):
        return str(exc)
    if isinstance(exc, urllib.error.HTTPError):
        return "HTTP %s" % exc.code
    if isinstance(exc, urllib.error.URLError):
        reason = getattr(exc, "reason", exc)
        return ("网络错误：%s" % reason)[:160]
    if isinstance(exc, (TimeoutError, socket.timeout)):
        return "请求超时"
    return ("%s: %s" % (type(exc).__name__, exc))[:160]


# --------------------------------------------------------------------------
# 属性解析
# --------------------------------------------------------------------------
def parse_scalar(v):
    if v is None:
        return None
    if isinstance(v, (bool, int, float)):
        return v
    s = str(v).strip()
    if s == "":
        return None
    try:
        return json.loads(s)
    except Exception:
        try:
            return float(s)
        except Exception:
            return s


def to_bool(v):
    if v is None:
        return None
    if isinstance(v, bool):
        return v
    if isinstance(v, (int, float)):
        return v != 0
    s = str(v).strip().lower()
    if s in ("true", "1", "yes", "on"):
        return True
    if s in ("false", "0", "no", "off"):
        return False
    return None


def to_number(v):
    if v is None or isinstance(v, bool):
        return None
    if isinstance(v, (int, float)):
        return float(v)
    try:
        return float(str(v).strip())
    except Exception:
        return None


def parse_control_properties(props: dict, ts_ms: int) -> dict:
    """解析控制决策四项。只接受与最新属性包同批（时间差 ≤ CONTROL_FRESH_MS）
    的上报，避免把 OneNET 保留的陈旧值或按照度推断的昼夜当成固件决策；
    旧固件不上报它们时 value/ts 均为 None。"""
    ctrl = {}
    for ident in CONTROL_FIELDS:
        prop = props.get(ident) or {}
        t_ms = int(prop.get("time") or 0)
        raw = prop.get("value")
        fresh = 0 < t_ms and 0 <= ts_ms - t_ms <= CONTROL_FRESH_MS
        val = None
        if fresh:
            if ident == "is_night":
                b = to_bool(raw)
                if b is not None:
                    val = b
            elif ident in ("alarm_level", "scene_id"):
                num = to_number(raw)
                lo, hi = CONTROL_RANGES[ident]
                if num is not None and float(num).is_integer() and lo <= num <= hi:
                    val = int(num)
            else:  # target_temp
                num = to_number(raw)
                lo, hi = CONTROL_RANGES[ident]
                if num is not None and lo <= num <= hi:
                    val = round(float(num), 1)
        ctrl[ident] = {"value": val, "ts": t_ms / 1000.0 if val is not None else None}
    return ctrl


def build_control_block(ctrl) -> dict:
    """统一 API 结构：每项包含 value 与各自更新时间 ts（设备属性时间，秒）。"""
    src = ctrl if isinstance(ctrl, dict) else {}
    out = {}
    reported = 0
    for field in CONTROL_FIELDS:
        entry = src.get(field) or {}
        val = entry.get("value")
        ts = entry.get("ts")
        if val is None:
            out[field] = {"value": None, "ts": None}
        else:
            out[field] = {"value": val, "ts": ts}
            reported += 1
    out["pending"] = reported == 0
    out["reported"] = reported
    out["expected"] = len(CONTROL_FIELDS)
    out["missing"] = [f for f in CONTROL_FIELDS if out[f]["value"] is None]
    out["executed"] = False
    out["note"] = "控制算法计算的建议（影子模式），不代表空调已执行"
    return out


def parse_properties(items: list) -> dict:
    """OneNET stores each latest property independently. STM32 publishes all
    validity flags and valid numeric values in the same packet and OneNET
    timestamps all members of that packet identically."""
    props = {}
    for item in items:
        if not isinstance(item, dict) or not item.get("identifier"):
            continue
        try:
            t_ms = int(float(item.get("time") or 0))
        except (ValueError, OverflowError, TypeError):
            t_ms = 0
        ident = str(item["identifier"])
        if ident not in props or t_ms >= props[ident]["time"]:
            props[ident] = {
                "value": parse_scalar(item.get("value")),
                "time": t_ms,
                "data_type": item.get("data_type"),
            }

    flag_names = {key: key for key in FLAG_FIELDS}
    # Public rows retain light_valid as an alias for the OneNET lux_valid field.
    flag_names["light_valid"] = "lux_valid"
    flags = {key: to_bool(props.get(ident, {}).get("value"))
             for key, ident in flag_names.items()}
    flag_times = {key: props.get(ident, {}).get("time", 0)
                  for key, ident in flag_names.items()}
    metric_times, values = {}, {}
    for key, ident in METRIC_LABELS.items():
        prop = props.get(ident, {})
        t_ms = prop.get("time", 0)
        if t_ms > 0:
            metric_times[key] = t_ms / 1000.0
        raw = to_number(prop.get("value"))
        min_v, max_v = METRIC_RANGES[key]
        coherent = t_ms > 0 and all(
            flags[gate] is True and flag_times[gate] == t_ms
            for gate in METRIC_GATES[key]
        )
        values[key] = (int(round(raw)) if key in ("hr", "spo2") else round(raw, 1)) \
            if coherent and raw is not None and min_v <= raw <= max_v else None
    ts_ms = max((p["time"] for p in props.values()), default=0)
    ctrl = parse_control_properties(props, ts_ms)
    derived_night = values["light"] < 15.0 if values["light"] is not None else None
    # 设备上报的 is_night（控制决策）优先；旧固件未上报时保留按有效照度推断的昼夜显示。
    night = ctrl["is_night"]["value"]
    if night is None:
        night = derived_night
    return {
        "ts": ts_ms / 1000.0 if ts_ms > 0 else None,
        "present": [k for k in REQUIRED_IDENTIFIERS if k in props],
        "missing": [k for k in REQUIRED_IDENTIFIERS if k not in props],
        **flags,
        **values,
        "is_night": night,
        "ctrl": ctrl,
        "raw_props": props,
        "metric_times": metric_times,
        "flag_times": {key: t / 1000.0 for key, t in flag_times.items() if t > 0},
    }


def _bool_int(v):
    if v is None:
        return None
    return 1 if v else 0


# --------------------------------------------------------------------------
# SQLite 存储
# --------------------------------------------------------------------------
class Storage:
    _columns = (
        "ts, hr, spo2, temp, humi, light, finger_present, hr_valid, spo2_valid, "
        "dht_valid, light_valid, is_night, hr_ts, spo2_ts, temp_ts, humi_ts, "
        "light_ts, precise_times, break_before, received_at, "
        "ctrl_night, alarm_level, scene_id, target_temp, "
        "ctrl_night_ts, alarm_level_ts, scene_id_ts, target_temp_ts"
    )

    def __init__(self, path: str):
        folder = os.path.dirname(os.path.abspath(path))
        if folder:
            os.makedirs(folder, exist_ok=True)
        self.path = path
        self._db = sqlite3.connect(path, check_same_thread=False)
        self._lock = threading.RLock()
        with self._lock:
            self._db.execute("PRAGMA journal_mode=WAL")
            self._db.execute("PRAGMA synchronous=NORMAL")
            self._db.execute(
                """
                CREATE TABLE IF NOT EXISTS samples (
                    ts REAL PRIMARY KEY,
                    hr INTEGER,
                    spo2 INTEGER,
                    temp REAL,
                    humi REAL,
                    light REAL,
                    finger_present INTEGER,
                    hr_valid INTEGER,
                    spo2_valid INTEGER,
                    dht_valid INTEGER,
                    is_night INTEGER,
                    received_at REAL NOT NULL
                )
                """
            )
            self._db.execute(
                """
                CREATE TABLE IF NOT EXISTS status_events (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    ts REAL NOT NULL,
                    field TEXT NOT NULL,
                    old_value INTEGER,
                    new_value INTEGER,
                    received_at REAL NOT NULL,
                    UNIQUE(ts, field)
                )
                """
            )
            self._db.execute(
                """
                CREATE TABLE IF NOT EXISTS link_events (
                    id INTEGER PRIMARY KEY AUTOINCREMENT,
                    at REAL NOT NULL,
                    kind TEXT NOT NULL,
                    detail TEXT
                )
                """
            )
            # 旧库迁移：增加光照有效性列（旧记录保持 NULL）
            cols = [r[1] for r in self._db.execute("PRAGMA table_info(samples)")]
            if "light_valid" not in cols:
                self._db.execute("ALTER TABLE samples ADD COLUMN light_valid INTEGER")
            # These columns preserve the timestamp belonging to each sensor
            # property.  Existing rows remain untouched and fall back to the
            # row timestamp at read time for backwards compatibility.
            for col in ("hr_ts", "spo2_ts", "temp_ts", "humi_ts", "light_ts"):
                if col not in cols:
                    self._db.execute("ALTER TABLE samples ADD COLUMN %s REAL" % col)
            for col in ("precise_times", "break_before"):
                if col not in cols:
                    self._db.execute("ALTER TABLE samples ADD COLUMN %s INTEGER" % col)
            # 控制决策四字段（来自固件的 is_night / alarm_level / scene_id / target_temp）。
            # 旧库只追加可空列，原有记录保持 NULL，不改写既有数据。
            for col, typ in (
                ("ctrl_night", "INTEGER"), ("alarm_level", "INTEGER"),
                ("scene_id", "INTEGER"), ("target_temp", "REAL"),
                ("ctrl_night_ts", "REAL"), ("alarm_level_ts", "REAL"),
                ("scene_id_ts", "REAL"), ("target_temp_ts", "REAL"),
            ):
                if col not in cols:
                    self._db.execute("ALTER TABLE samples ADD COLUMN %s %s" % (col, typ))
            self._db.commit()

    def insert_sample(self, row: dict, received_at: float) -> bool:
        ts = float(row["ts"])
        values = (
            ts, row.get("hr"), row.get("spo2"), row.get("temp"), row.get("humi"),
            row.get("light"), _bool_int(row.get("finger_present")),
            _bool_int(row.get("hr_valid")), _bool_int(row.get("spo2_valid")),
            _bool_int(row.get("dht_valid")), _bool_int(row.get("light_valid")),
            _bool_int(row.get("is_night")), received_at,
            row.get("hr_ts"), row.get("spo2_ts"), row.get("temp_ts"),
            row.get("humi_ts"), row.get("light_ts"),
            1, _bool_int(row.get("break_before", False)),
            _bool_int(row.get("ctrl_night")),
            row.get("alarm_level"), row.get("scene_id"), row.get("target_temp"),
            row.get("ctrl_night_ts"), row.get("alarm_level_ts"),
            row.get("scene_id_ts"), row.get("target_temp_ts"),
        )
        with self._lock:
            prev = self._db.execute(
                "SELECT finger_present, hr_valid, spo2_valid, dht_valid, light_valid "
                "FROM samples WHERE ts < ? ORDER BY ts DESC LIMIT 1",
                (ts,),
            ).fetchone()
            cur = self._db.execute(
                "INSERT OR IGNORE INTO samples "
                "(ts, hr, spo2, temp, humi, light, finger_present, hr_valid, spo2_valid, "
                " dht_valid, light_valid, is_night, received_at, hr_ts, spo2_ts, temp_ts, "
                " humi_ts, light_ts, precise_times, break_before, ctrl_night, alarm_level, "
                " scene_id, target_temp, ctrl_night_ts, alarm_level_ts, scene_id_ts, "
                " target_temp_ts) "
                "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, "
                " ?, ?, ?, ?, ?, ?, ?, ?)",
                values,
            )
            inserted = cur.rowcount > 0
            if inserted and prev is not None:
                for idx, field in enumerate(FLAG_FIELDS):
                    old_v, new_v = prev[idx], values[6 + idx]
                    if old_v is not None and new_v is not None and old_v != new_v:
                        self._db.execute(
                            "INSERT OR IGNORE INTO status_events "
                            "(ts, field, old_value, new_value, received_at) VALUES (?, ?, ?, ?, ?)",
                            (ts, field, old_v, new_v, received_at),
                        )
            self._db.commit()
            return inserted

    def add_link_event(self, at: float, kind: str, detail: str = "") -> None:
        with self._lock:
            self._db.execute(
                "INSERT INTO link_events (at, kind, detail) VALUES (?, ?, ?)",
                (at, kind, detail[:200]),
            )
            self._db.commit()

    @staticmethod
    def _decode(rows, gap_after, links=()) -> list:
        out = []
        starts = [event["at"] for event in links
                  if event["kind"] in ("api_error", "device_offline")]
        previous_ts = previous_received = None
        prev_metric_times = {}
        for r in rows:
            ts, received = r[0], r[19]
            broken = bool(r[18]) or (previous_ts is not None and (
                ts - previous_ts > gap_after
                or any(previous_received < at <= received for at in starts)
            ))
            item = {
                "ts": ts, "break_before": broken,
                "legacy_time": not bool(r[17]),
                **{key: None if r[i] is None else bool(r[i])
                   for i, key in enumerate((*FLAG_FIELDS, "is_night"), 6)},
            }
            times = {}
            for i, key in enumerate(METRIC_FIELDS):
                metric_ts = r[12+i]
                if metric_ts is not None:
                    times[key] = metric_ts
                elif not r[17] and r[i+1] is not None:
                    times[key] = ts
                actual = times.get(key)
                value = r[i+1]
                if (actual is None or any(item[g] is not True for g in METRIC_GATES[key])
                        or (actual <= prev_metric_times.get(key, -1))):
                    value = None
                if value is not None:
                    prev_metric_times[key] = actual
                item[key] = value
            item["times"] = times
            # 控制决策四字段（旧记录为 NULL，不补造）；各自保留属性时间
            item["ctrl_night"] = None if r[20] is None else bool(r[20])
            item["alarm_level"] = r[21]
            item["scene_id"] = r[22]
            item["target_temp"] = r[23]
            item["ctrl_night_ts"] = r[24]
            item["alarm_level_ts"] = r[25]
            item["scene_id_ts"] = r[26]
            item["target_temp_ts"] = r[27]
            item["ctrl_times"] = {
                "is_night": r[24], "alarm_level": r[25],
                "scene_id": r[26], "target_temp": r[27],
            }
            item["control"] = build_control_block({
                "is_night": {"value": item["ctrl_night"], "ts": r[24]},
                "alarm_level": {"value": item["alarm_level"], "ts": r[25]},
                "scene_id": {"value": item["scene_id"], "ts": r[26]},
                "target_temp": {"value": item["target_temp"], "ts": r[27]},
            })
            out.append(item)
            previous_ts, previous_received = ts, received
        return out

    def history(self, limit: int = 300, gap_after: float = 6.0, links=()) -> list:
        limit = max(1, min(int(limit), 5000))
        with self._lock:
            rows = self._db.execute(
                f"SELECT {self._columns} FROM samples ORDER BY ts DESC LIMIT ?", (limit,)
            ).fetchall()
        return self._decode(reversed(rows), gap_after, links)

    def count(self) -> int:
        with self._lock:
            return int(self._db.execute("SELECT COUNT(*) FROM samples").fetchone()[0])

    def last_valid_values(self) -> dict:
        """The last real value is independent of the chart window."""
        with self._lock:
            result = {}
            for metric, gates in METRIC_GATES.items():
                gate_sql = " AND ".join(f"{key}=1" for key in gates)
                metric_ts = f"COALESCE({metric}_ts, CASE WHEN precise_times IS NULL THEN ts END)"
                # Search backwards by row time first. A modern coherent report
                # carries the packet time and cannot be newer than its row.
                row = self._db.execute(
                    f"SELECT {metric}, {metric_ts}, ts FROM samples "
                    f"WHERE {metric} IS NOT NULL AND {gate_sql} AND {metric_ts} IS NOT NULL "
                    "ORDER BY ts DESC LIMIT 1"
                ).fetchone()
                if row:
                    latest_ts = row[1]
                    # Ties identify the original stored row, not later polls.
                    row = self._db.execute(
                        f"SELECT {metric}, {metric_ts}, ts FROM samples "
                        f"WHERE ts>=? AND {metric} IS NOT NULL AND {gate_sql} "
                        f"AND {metric_ts}>=? ORDER BY {metric_ts} DESC, ts ASC LIMIT 1",
                        (latest_ts, latest_ts),
                    ).fetchone()
                    result[metric] = {"value": row[0], "ts": row[1], "sample_ts": row[2]}
            return result

    def _latest_measurement_rows(self, target, gap_after, links):
        """Walk until the containing finger-present period ends in either direction."""
        descending, ascending = [], []
        breaks = [event["at"] for event in links
                  if event["kind"] in ("api_error", "device_offline")]

        def split(old, new):
            return (new[0]-old[0] > gap_after or new[18]
                    or any(old[19] < at <= new[19] for at in breaks))

        def collect_backward():
            cursor, previous = target, None
            op = "<="
            while True:
                batch = self._db.execute(
                    f"SELECT {self._columns} FROM samples WHERE ts {op} ? "
                    "ORDER BY ts DESC LIMIT 256", (cursor,),
                ).fetchall()
                for row in batch:
                    if row[6] != 1 or (previous is not None and split(row, previous)):
                        return
                    descending.append(row)
                    previous = row
                if len(batch) < 256:
                    return
                cursor = batch[-1][0]
                op = "<"

        with self._lock:
            collect_backward()
            if not descending:
                return []
            # Seed continuity with the target while traversing forward.
            ascending.append(descending[0])
            cursor = target
            while True:
                batch = self._db.execute(
                    f"SELECT {self._columns} FROM samples WHERE ts>? ORDER BY ts LIMIT 256",
                    (cursor,),
                ).fetchall()
                for row in batch:
                    if row[6] != 1 or split(ascending[-1], row):
                        return self._decode([*reversed(descending), *ascending[1:]], gap_after, links)
                    ascending.append(row)
                if len(batch) < 256:
                    return self._decode([*reversed(descending), *ascending[1:]], gap_after, links)
                cursor = batch[-1][0]

    def latest_measurements(self, last_by_metric, gap_after, links) -> dict:
        periods, out = {}, {}
        for metric in ("hr", "spo2"):
            if metric not in last_by_metric:
                out[metric] = []
                continue
            target = last_by_metric[metric]["sample_ts"]
            rows = next((period for period in periods.values()
                         if period and period[0]["ts"] <= target <= period[-1]["ts"]), None)
            if rows is None:
                rows = self._latest_measurement_rows(target, gap_after, links)
                periods[target] = rows
            out[metric] = rows
        return out

    def events(self, limit: int = 100) -> dict:
        limit = max(1, min(int(limit), 1000))
        with self._lock:
            st = self._db.execute(
                "SELECT ts, field, old_value, new_value, received_at FROM status_events "
                "ORDER BY id DESC LIMIT ?",
                (limit,),
            ).fetchall()
            lk = self._db.execute(
                "SELECT at, kind, detail FROM link_events ORDER BY id DESC LIMIT ?",
                (limit,),
            ).fetchall()
        return {
            "status_events": [
                {"ts": r[0], "field": r[1], "old": r[2], "new": r[3], "received_at": r[4]}
                for r in reversed(st)
            ],
            "link_events": [
                {"at": r[0], "kind": r[1], "detail": r[2]} for r in reversed(lk)
            ],
        }

    def close(self):
        with self._lock:
            self._db.close()


# --------------------------------------------------------------------------
# 轮询与状态聚合
# --------------------------------------------------------------------------
class Monitor:
    def __init__(self, cfg: dict, storage: Storage):
        self.cfg = cfg
        self.storage = storage
        self.signer = AuthSigner(cfg)
        self._lock = threading.Lock()
        self._api_ok = False
        self._api_error = None
        self._last_success = None
        self._last_poll_at = None
        self._latest = None
        self._has_current_properties = False
        self._break_pending = False
        self._period_floor = None
        self._poll_count = 0
        self._error_count = 0
        self._prev_api_ok = None
        self._prev_online = None
        self._last_log_signature = None
        self._last_log_time = 0.0

    def poll_once(self) -> dict:
        cfg = self.cfg
        now = time.time()
        try:
            items = self.read_properties() if hasattr(self,"read_properties") else fetch_properties(cfg, self.signer.token())
            parsed = parse_properties(items)
        except Exception as exc:
            msg = describe_error(exc)
            with self._lock:
                was_ok = self._prev_api_ok
                self._api_ok = False
                self._api_error = msg
                self._last_poll_at = now
                self._error_count += 1
                self._poll_count += 1
                self._prev_api_ok = False
                self._prev_online = False
                self._has_current_properties = False
                self._break_pending = True
            if was_ok is not False:
                self.storage.add_link_event(now, "api_error", msg)
            self._log_transition({"api_ok": False, "api_error": msg})
            return {"ok": False, "error": msg}

        ts = parsed["ts"]
        ctrl = parsed["ctrl"]
        sample = {
            "ts": ts,
            "hr": parsed["hr"],
            "spo2": parsed["spo2"],
            "temp": parsed["temp"],
            "humi": parsed["humi"],
            "light": parsed["light"],
            "finger_present": parsed["finger_present"],
            "hr_valid": parsed["hr_valid"],
            "spo2_valid": parsed["spo2_valid"],
            "dht_valid": parsed["dht_valid"],
            "light_valid": parsed["light_valid"],
            "is_night": parsed["is_night"],
            # 控制决策：仅当固件与最新属性包同批上报时才非空
            "ctrl": ctrl,
            "ctrl_night": ctrl["is_night"]["value"],
            "ctrl_night_ts": ctrl["is_night"]["ts"],
            "alarm_level": ctrl["alarm_level"]["value"],
            "alarm_level_ts": ctrl["alarm_level"]["ts"],
            "scene_id": ctrl["scene_id"]["value"],
            "scene_id_ts": ctrl["scene_id"]["ts"],
            "target_temp": ctrl["target_temp"]["value"],
            "target_temp_ts": ctrl["target_temp"]["ts"],
            "hr_ts": parsed["metric_times"].get("hr"),
            "spo2_ts": parsed["metric_times"].get("spo2"),
            "temp_ts": parsed["metric_times"].get("temp"),
            "humi_ts": parsed["metric_times"].get("humi"),
            "light_ts": parsed["metric_times"].get("light"),
            "times": dict(parsed["metric_times"]),
            "flag_times": dict(parsed["flag_times"]),
        }
        previous_ts = self._latest["ts"] if self._latest else None
        stamp = ts if ts is not None else previous_ts
        age = max(0.0, now - stamp) if stamp is not None else None
        offline_after = float(cfg["offline_after_s"])
        online = age is not None and age <= offline_after
        gap_after = float(cfg.get("gap_after_s", 6.0))
        fresh_packet = ts is not None and (previous_ts is None or ts > previous_ts)
        begins_period = fresh_packet and (self._period_floor is None or self._break_pending or (
            previous_ts is not None and ts - previous_ts > gap_after
        ))
        sample["break_before"] = bool(begins_period and self._period_floor is not None)
        inserted = self.storage.insert_sample(sample, now) if fresh_packet else False
        with self._lock:
            prev_api = self._prev_api_ok
            prev_online = self._prev_online
            self._api_ok = True
            self._api_error = None
            self._last_success = now
            self._last_poll_at = now
            self._poll_count += 1
            self._prev_api_ok = True
            self._prev_online = online
            if begins_period and online:
                self._period_floor = ts
                self._break_pending = False
            if not online:
                self._break_pending = True
            self._has_current_properties = ts is not None and (previous_ts is None or ts >= previous_ts)
            if self._has_current_properties:
                self._latest = dict(sample)
        if prev_api is False:
            self.storage.add_link_event(now, "api_recovered", "")
        if prev_online is True and not online:
            self.storage.add_link_event(now, "device_offline", "超过 %.0f 秒没有新属性" % offline_after)
        elif prev_online is False and online:
            self.storage.add_link_event(now, "device_online", "")
        self._log_transition({
            "api_ok": True,
            "online": online,
            "ts": ts,
            "inserted": inserted,
            "finger_present": parsed["finger_present"],
            "hr_valid": parsed["hr_valid"],
            "spo2_valid": parsed["spo2_valid"],
            "dht_valid": parsed["dht_valid"],
            "light_valid": parsed["light_valid"],
            "hr": parsed["hr"],
            "spo2": parsed["spo2"],
            "temp": parsed["temp"],
            "humi": parsed["humi"],
            "light": parsed["light"],
            "ctrl_night": parsed["ctrl"]["is_night"]["value"],
            "scene_id": parsed["ctrl"]["scene_id"]["value"],
            "alarm_level": parsed["ctrl"]["alarm_level"]["value"],
            "target_temp": parsed["ctrl"]["target_temp"]["value"],
            "age": round(age, 1) if age is not None else None,
        })
        return {"ok": True, "sample": sample, "inserted": inserted}

    def _log_transition(self, info: dict):
        """只在状态变化或每 30 秒打印一次，避免刷屏；不包含任何密钥。"""
        now = time.time()
        sig = (
            info.get("api_ok"), info.get("online"),
            info.get("finger_present"), info.get("hr_valid"),
            info.get("spo2_valid"), info.get("dht_valid"),
            info.get("light_valid"),
            info.get("ctrl_night"), info.get("scene_id"),
            info.get("alarm_level"), info.get("target_temp"),
        )
        if sig == self._last_log_signature and now - self._last_log_time < 30:
            return
        self._last_log_signature = sig
        self._last_log_time = now
        stamp = time.strftime("%H:%M:%S")
        if not info.get("api_ok"):
            print("[%s] 数据源接口异常：%s" % (stamp, info.get("api_error")))
            return
        print(
            "[%s] 数据源正常 F=%s HRV=%s SVALID=%s DHTV=%s LUXV=%s HR=%s SpO2=%s T=%s H=%s LUX=%s CTRL=N%s/S%s/A%s/T%s age=%ss%s"
            % (
                stamp,
                _fmt_bool(info.get("finger_present")),
                _fmt_bool(info.get("hr_valid")),
                _fmt_bool(info.get("spo2_valid")),
                _fmt_bool(info.get("dht_valid")),
                _fmt_bool(info.get("light_valid")),
                info.get("hr"), info.get("spo2"),
                info.get("temp"), info.get("humi"), info.get("light"),
                "-" if info.get("ctrl_night") is None else int(bool(info.get("ctrl_night"))),
                "-" if info.get("scene_id") is None else info.get("scene_id"),
                "-" if info.get("alarm_level") is None else info.get("alarm_level"),
                "-" if info.get("target_temp") is None else info.get("target_temp"),
                info.get("age"),
                "" if info.get("online") else "  [设备离线]",
            )
        )

    @staticmethod
    def _current_reason(row: dict, metric: str, now: float, stale_after: float) -> str:
        flags = row.get("flag_times") or {}
        gates = METRIC_GATES[metric]
        if metric in ("hr", "spo2") and row.get("finger_present") is False:
            finger_ts = flags.get("finger_present")
            return "finger_absent" if finger_ts is not None and now - finger_ts <= stale_after else "expired"
        if any(row.get(gate) is False for gate in gates):
            return "invalid"
        if any(row.get(gate) is not True for gate in gates):
            return "unmeasured"
        return "awaiting_current_report"

    @classmethod
    def _metric_states(cls, last_valid, current, now, api_ok, api_error, online,
                       data_age, stale_after, hold_after, period_floor, break_pending) -> dict:
        states = {}
        current = current or {}
        for metric in METRIC_FIELDS:
            current_ts = (current.get("times") or {}).get(metric)
            last = last_valid.get(metric)
            last_age = max(0.0, now - last["ts"]) if last else None
            reason = cls._current_reason(current, metric, now, stale_after)
            within_period = not break_pending and period_floor is not None
            current_age = now - current_ts if current_ts is not None else None
            if not api_ok and api_error:
                state, reason = "interface_error", "interface_error"
            elif data_age is None:
                state, reason = "unmeasured", "unmeasured"
            elif not online:
                state, reason = "offline", "offline"
            elif data_age >= stale_after:
                state, reason = "expired", "expired"
            elif (within_period and current.get(metric) is not None
                  and current_ts is not None and current_ts >= period_floor
                  and -1.0 <= current_age < stale_after):
                state, reason = "realtime", "valid"
            elif (within_period and last and last["ts"] >= period_floor
                  and 0 <= last_age <= hold_after
                  and reason in ("finger_absent", "invalid", "awaiting_current_report")):
                state = "held"
            elif reason in ("expired", "awaiting_current_report") and current_ts is not None and current_age >= stale_after:
                state, reason = "expired", ("awaiting_current_report" if current.get(metric) is None else "expired")
                if metric in ("hr", "spo2") and current.get("finger_present") is True and current.get(metric) is None:
                    state = "measuring"
            elif reason in ("finger_absent", "unmeasured"):
                state = "unmeasured"
            else:
                state = "measuring"
            display = display_ts = None
            if state == "realtime":
                display, display_ts = current[metric], current_ts
            elif state in ("held", "offline", "interface_error") and last:
                display, display_ts = last["value"], last["ts"]
            states[metric] = {
                "value": display,
                "value_ts": display_ts,
                "last_value": last["value"] if last else None,
                "last_valid_at": last["ts"] if last else None,
                "last_sample_ts": last["sample_ts"] if last else None,
                "age": last_age,
                "state": state,
                "reason": reason,
                "flag_at": max(((current.get("flag_times") or {}).get(g, 0)
                                for g in METRIC_GATES[metric]), default=0) or None,
                "held": state == "held",
                "valid_sample": state == "realtime",
                "alarm_eligible": state == "realtime" and metric in ("hr", "spo2"),
            }
        return states

    @staticmethod
    def _measurement_records(history: list) -> list:
        records, active = [], None
        prev_valid_ts = None
        for row in history:
            if row.get("break_before") or row.get("finger_present") is not True:
                if active:
                    records.append(active)
                active = None
                prev_valid_ts = None
            if row.get("finger_present") is not True:
                continue
            ts = row["ts"]
            if active is None:
                active = {"start": ts, "end": ts, "duration": 0.0, "samples": 0,
                          "values": {"hr": [], "spo2": []}}
            active["end"] = ts
            if any(row.get(k) is not None for k in ("hr", "spo2")):
                active["samples"] += 1
                if prev_valid_ts is not None:
                    active["duration"] += ts - prev_valid_ts
                prev_valid_ts = ts
            else:
                prev_valid_ts = None
            for metric, vals in active["values"].items():
                if row.get(metric) is not None:
                    vals.append(row[metric])
        if active:
            records.append(active)
        out = []
        for item in records:
            if not item["samples"]:
                continue
            vals_by_metric = item.pop("values")
            for metric, vals in vals_by_metric.items():
                item[metric] = {
                    "count": len(vals),
                    "min": min(vals) if vals else None,
                    "max": max(vals) if vals else None,
                    "avg": round(sum(vals) / len(vals), 2) if vals else None,
                }
            out.append(item)
        return out[-20:]

    def snapshot(self) -> dict:
        cfg = self.cfg
        now = time.time()
        offline_after = float(cfg["offline_after_s"])
        stale_after = float(cfg["stale_after_s"])
        hold_after = float(cfg.get("hold_after_s", 10.0))
        gap_after = float(cfg.get("gap_after_s", 6.0))
        events = self.storage.events(1000)["link_events"]
        history = self.storage.history(int(cfg["history_limit"]), gap_after, events)
        with self._lock:
            latest = dict(self._latest) if self._latest else None
            current = latest if self._has_current_properties else None
            api_ok = self._api_ok
            api_error = self._api_error
            last_success = self._last_success
            last_poll_at = self._last_poll_at
            poll_count = self._poll_count
            error_count = self._error_count
            period_floor = self._period_floor
            break_pending = self._break_pending
        if latest is None and history:
            latest = history[-1]
        ts = latest["ts"] if latest else None
        age = max(0.0, now - ts) if ts is not None else None
        online = bool(api_ok and age is not None and age <= offline_after)
        last_valid = self.storage.last_valid_values()
        # A returned value whose packet timestamp matches this successful
        # query stays eligible even if the DB already contains the same row.
        if current and online and not break_pending:
            for metric in METRIC_FIELDS:
                t = current.get("times", {}).get(metric)
                if (current[metric] is not None and t is not None
                        and (metric not in last_valid or t > last_valid[metric]["ts"])):
                    last_valid[metric] = {"value": current[metric], "ts": t,
                                          "sample_ts": current["ts"]}
        metrics = self._metric_states(
            last_valid, current, now, api_ok, api_error, online, age,
            stale_after, hold_after, period_floor, break_pending,
        )
        latest_measurements = self.storage.latest_measurements(last_valid, gap_after, events)
        # 控制决策：四项来自设备上报（latest 为实时样本或历史记录均可），各自带更新时间；
        # 固件未上报时 value/ts 均为 None，pending=true（不补默认值、不用模拟值）。
        latest_ctrl = None
        if latest:
            if isinstance(latest.get("ctrl"), dict):
                latest_ctrl = latest["ctrl"]
            else:
                latest_ctrl = {
                    "is_night": {"value": latest.get("ctrl_night"),
                                 "ts": latest.get("ctrl_night_ts")},
                    "alarm_level": {"value": latest.get("alarm_level"),
                                    "ts": latest.get("alarm_level_ts")},
                    "scene_id": {"value": latest.get("scene_id"),
                                 "ts": latest.get("scene_id_ts")},
                    "target_temp": {"value": latest.get("target_temp"),
                                    "ts": latest.get("target_temp_ts")},
                }
        control = build_control_block(latest_ctrl)
        snap = {
            "source": "onenet",
            "server_time": now,
            "api_ok": api_ok,
            "api_error": api_error,
            "online": online,
            "device": cfg["device_name"],
            "product": cfg["product_id"],
            "last_success": last_success,
            "last_poll_at": last_poll_at,
            "ts": ts,
            "data_age": age,
            "stale_after": stale_after,
            "offline_after": offline_after,
            "poll_count": poll_count,
            "error_count": error_count,
            "finger_present": latest.get("finger_present") if latest else None,
            "hr_valid": latest.get("hr_valid") if latest else None,
            "spo2_valid": latest.get("spo2_valid") if latest else None,
            "dht_valid": latest.get("dht_valid") if latest else None,
            "heart_rate": latest.get("hr") if latest else None,
            "spo2": latest.get("spo2") if latest else None,
            "temperature": latest.get("temp") if latest else None,
            "humidity": latest.get("humi") if latest else None,
            "light": latest.get("light") if latest else None,
            "light_valid": latest.get("light_valid") if latest else None,
            "is_night": latest.get("is_night") if latest else None,
            # 控制决策四字段 + 各自更新时间（设备属性时间，秒）
            "control": control,
            "control_pending": control["pending"],
            "is_night_ts": control["is_night"]["ts"],
            "alarm_level": control["alarm_level"]["value"],
            "alarm_level_ts": control["alarm_level"]["ts"],
            "scene_id": control["scene_id"]["value"],
            "scene_id_ts": control["scene_id"]["ts"],
            "target_temp": control["target_temp"]["value"],
            "target_temp_ts": control["target_temp"]["ts"],
            "times": latest.get("times", {}) if latest else {},
            "history": history,
            "history_total": self.storage.count(),
            "metrics": metrics,
            "last_valid": {
                k: {"value": v["last_value"], "ts": v["last_valid_at"]}
                for k, v in metrics.items() if v["last_valid_at"] is not None
            },
            "hold_after": hold_after,
            "gap_after": gap_after,
            "latest_measurements": latest_measurements,
            "link_events": events[-100:],
            "measurements": self._measurement_records(history),
        }
        # 顶层兼容字段（前端 sample() 使用）
        snap["hr"] = snap["heart_rate"]
        snap["temp"] = snap["temperature"]
        snap["humi"] = snap["humidity"]
        snap["dht_crc_ok"] = None
        return snap


def _fmt_bool(v):
    if v is None:
        return "?"
    return "1" if v else "0"


def poll_loop(monitor: Monitor, interval: float, stop_event: threading.Event):
    interval = max(1.0, float(interval))
    while not stop_event.is_set():
        started = time.time()
        try:
            monitor.poll_once()
        except Exception as exc:  # 任何意外异常都不能让轮询线程退出
            msg = describe_error(exc)
            print("轮询异常：%s" % msg)
        elapsed = time.time() - started
        wait = interval - elapsed
        if wait < 0.05:
            wait = 0.05
        stop_event.wait(wait)


# --------------------------------------------------------------------------
# HTTP 服务
# --------------------------------------------------------------------------
def _add_mime_types():
    mimetypes.add_type("font/woff2", ".woff2")
    mimetypes.add_type("image/webp", ".webp")
    mimetypes.add_type("image/svg+xml", ".svg")
    mimetypes.add_type("text/javascript", ".js")
    mimetypes.add_type("text/css", ".css")


class DashboardHandler(SimpleHTTPRequestHandler):
    server_version = "BodyDiaryLocal/1.0"

    def __init__(self, request, client_address, server):
        directory = getattr(server, "dashboard_dir", DASHBOARD_DIR)
        super().__init__(request, client_address, server, directory=directory)

    def log_message(self, fmt, *args):
        if os.environ.get("ONENET_SERVER_VERBOSE") == "1":
            sys.stderr.write("[http] %s - %s\n" % (self.address_string(), fmt % args))

    def end_headers(self):
        self.send_header("Cache-Control", "no-store")
        self.send_header("X-Content-Type-Options", "nosniff")
        super().end_headers()

    def _send_json(self, obj, status=200):
        body = json.dumps(obj, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
        try:
            self.send_response(status)
            self.send_header("Content-Type", "application/json; charset=utf-8")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError, ConnectionAbortedError):
            pass

    def _query_int(self, params, name, default, low=1, high=5000):
        try:
            v = int(params.get(name, [str(default)])[0])
        except Exception:
            v = default
        return max(low, min(high, v))

    def do_GET(self):
        parsed = urllib.parse.urlsplit(self.path)
        path = parsed.path
        monitor = getattr(self.server, "monitor", None)
        storage = getattr(self.server, "storage", None)
        if path == "/api/state":
            if monitor is None:
                self._send_json({"error": "server not ready"}, 503)
            else:
                self._send_json(monitor.snapshot())
            return
        if path == "/api/history":
            params = urllib.parse.parse_qs(parsed.query)
            limit = self._query_int(params, "limit", 500)
            if storage is None:
                self._send_json({"error": "server not ready"}, 503)
            else:
                gap_after = float(monitor.cfg.get("gap_after_s", 6.0)) if monitor else 6.0
                hist = storage.history(limit, gap_after, storage.events(1000)["link_events"])
                self._send_json({"source": "onenet", "count": len(hist), "history": hist})
            return
        if path == "/api/events":
            params = urllib.parse.parse_qs(parsed.query)
            limit = self._query_int(params, "limit", 100, high=1000)
            if storage is None:
                self._send_json({"error": "server not ready"}, 503)
            else:
                data = storage.events(limit)
                data["source"] = "onenet"
                self._send_json(data)
            return
        if path == "/api/health":
            if monitor is None:
                self._send_json({"ok": False}, 503)
            else:
                snap = monitor.snapshot()
                self._send_json({
                    "ok": True,
                    "api_ok": snap["api_ok"],
                    "online": snap["online"],
                    "last_success": snap["last_success"],
                    "device": snap["device"],
                    "product": snap["product"],
                    "history_total": snap["history_total"],
                    "poll_count": snap["poll_count"],
                    "error_count": snap["error_count"],
                    "control_pending": snap["control_pending"],
                    "control_reported": snap["control"]["reported"],
                })
            return
        return super().do_GET()


class LocalHTTPServer(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = os.name != "nt"


def _port_in_use(host: str, port: int) -> bool:
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as s:
        s.settimeout(0.4)
        return s.connect_ex((host, port)) == 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description="身体日记 OneNET 真实数据后端")
    parser.add_argument("--config", default=DEFAULT_CONFIG, help="配置文件路径（默认 onenet_config.json）")
    parser.add_argument("--db", default=None, help="SQLite 路径（默认读配置）")
    parser.add_argument("--host", default=None, help="监听地址（默认 127.0.0.1）")
    parser.add_argument("--port", type=int, default=None, help="监听端口（默认 8123）")
    parser.add_argument("--once", action="store_true", help="只查询一次 OneNET 并打印脱敏摘要")
    parser.add_argument("--interval", type=float, default=None, help="轮询周期秒（默认 2.0）")
    parser.add_argument("--no-open", action="store_true", help="启动后不自动打开浏览器")
    args = parser.parse_args(argv)

    try:
        sys.stdout.reconfigure(line_buffering=True, errors="replace")
    except Exception:
        pass

    cfg = load_config(args.config)
    if args.interval:
        cfg["poll_interval_s"] = args.interval
    db_path = args.db or os.path.join(BASE_DIR, cfg["db_path"])
    host = args.host or cfg["http_host"]
    port = int(args.port or cfg["http_port"])

    storage = Storage(db_path)
    monitor = Monitor(cfg, storage)

    if args.once:
        result = monitor.poll_once()
        snap = monitor.snapshot()
        preview = {k: v for k, v in snap.items() if k not in ("history",)}
        preview["history_count_in_state"] = len(snap.get("history", []))
        print(json.dumps(preview, ensure_ascii=False, indent=2))
        storage.close()
        return 0 if result.get("ok") else 1

    if _port_in_use(host, port):
        print("端口 %s:%d 已被占用。" % (host, port))
        print("可能已经有一个看板服务在运行：请直接打开 http://%s:%d/index.html ，或关闭旧窗口后重试。" % (host, port))
        storage.close()
        return 2

    _add_mime_types()
    stop_event = threading.Event()
    poller = threading.Thread(
        target=poll_loop,
        args=(monitor, float(cfg["poll_interval_s"]), stop_event),
        name="onenet-poller",
        daemon=True,
    )
    poller.start()

    try:
        server = LocalHTTPServer((host, port), DashboardHandler)
    except OSError as exc:
        stop_event.set()
        print("无法监听 %s:%d：%s" % (host, port, exc))
        storage.close()
        return 2
    server.dashboard_dir = DASHBOARD_DIR
    server.monitor = monitor
    server.storage = storage

    print("=" * 62)
    print("身体日记 · 真实数据看板已启动")
    print("  看板地址 : http://%s:%d/index.html" % (host, port))
    print("  OneNET   : 产品 %s / 设备 %s" % (cfg["product_id"], cfg["device_name"]))
    print("  接口地址 : %s/thingmodel/query-device-property" % str(cfg["api_base"]).rstrip("/"))
    print("  鉴权方式 : 产品级安全鉴权（AccessKey 已加载，不显示、不写入网页或日志）")
    print("  轮询周期 : %.1f 秒" % float(cfg["poll_interval_s"]))
    print("  历史数据 : %s" % db_path)
    print("  演示模式 : 在地址后加 ?demo=1（浏览器生成模拟数据，不上传云端）")
    print("  停止服务 : Ctrl+C 或直接关闭本窗口")
    print("=" * 62)
    if not args.no_open:
        def _open_later():
            time.sleep(0.8)
            try:
                webbrowser.open("http://%s:%d/index.html" % (host, port))
            except Exception:
                pass
        threading.Thread(target=_open_later, daemon=True).start()
    try:
        server.serve_forever(poll_interval=0.5)
    except KeyboardInterrupt:
        print("\n正在停止服务…")
    finally:
        stop_event.set()
        server.server_close()
        storage.close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
