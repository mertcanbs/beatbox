#!/usr/bin/env python3
"""Groove MIDI Dataset -> core/src/prior/prior_tables.h, the context prior's tables.

Tables come from the train split; the score weights are fitted on validation; the test split is the held-out report.
Deterministic: same archive, same output.

    python3 -m venv /tmp/prior-venv && /tmp/prior-venv/bin/pip install -r tools/prior-builder/requirements.txt
    /tmp/prior-venv/bin/python tools/prior-builder/build_prior.py
"""

import argparse
import csv
import hashlib
import io
import math
import os
import sys
import urllib.request
import zipfile

import mido
import numpy as np

URL = 'https://storage.googleapis.com/magentadata/datasets/groove/groove-v1.0.0-midionly.zip'
SHA256 = '651cbc524ffb891be1a3e46d89dc82a1cecb09a57c748c7b45b844c4841dcc1e'

DRUMS = ['Kick', 'Snare', 'Rim', 'ClosedHat', 'OpenHat', 'TomHigh', 'TomMid', 'TomLow', 'Crash']
KICK, SNARE, RIM, CLOSED, OPEN, TOM_HIGH, TOM_MID, TOM_LOW, CRASH = range(9)
ND = len(DRUMS)

# Roland TD-11 pitches as recorded. Ride bow/edge keep time like a closed hat, so they become ClosedHat.
# Dropped: 44 hat pedal (played by foot under the groove; nobody voices it), 53 ride bell.
PITCH = {36: KICK, 38: SNARE, 40: SNARE, 37: RIM, 42: CLOSED, 22: CLOSED, 51: CLOSED, 59: CLOSED, 46: OPEN, 26: OPEN,
         48: TOM_HIGH, 50: TOM_HIGH, 45: TOM_MID, 47: TOM_MID, 43: TOM_LOW, 58: TOM_LOW,
         49: CRASH, 55: CRASH, 57: CRASH, 52: CRASH}

# A mouth makes one sound at a time: in the mouth view each step keeps only its first drum in this order.
MONO_ORDER = [KICK, SNARE, CRASH, TOM_HIGH, TOM_MID, TOM_LOW, RIM, OPEN, CLOSED]
VIEWS = (0.5, 0.5)  # weights of the full-kit and mouth views

GHOST = 0.4  # hits softer than this share of the drum's 90th-percentile velocity in the performance are ghosts
WINDOW_BARS = (1, 2, 4, 8)
FILL_BARS = (2, 4, 8)
DENSITY_MIN, DENSITY_STEP, DENSITY_POINTS = -2.0, 0.5, 15  # log2 hits per bar, 0.25 .. 32
DENSITY_BANDWIDTH = 0.35
FILL_BINS = 7
PAIR_PSEUDO = 20.0


def fetch(cache):
    os.makedirs(cache, exist_ok=True)
    path = os.path.join(cache, os.path.basename(URL))
    if not os.path.exists(path):
        print('downloading', URL, file=sys.stderr)
        urllib.request.urlretrieve(URL, path + '.part')
        os.replace(path + '.part', path)
    with open(path, 'rb') as f:
        if hashlib.sha256(f.read()).hexdigest() != SHA256:
            sys.exit(f'{path}: checksum mismatch')
    return path


def swing_point(phases):
    # Swung or triplet off-beats sit near 2/3 of the beat; map them back onto the straight 8th.
    straight = np.count_nonzero(np.abs(phases - 0.5) < 0.06)
    swung = phases[np.abs(phases - 2 / 3) < 0.08]
    if len(swung) > 1.5 * straight and len(swung) > 0.05 * len(phases):
        return float(np.median(swung))
    return 0.5


def performance(data, bars):
    midi = mido.MidiFile(file=io.BytesIO(data))
    events, tick = [], 0
    for msg in mido.merge_tracks(midi.tracks):
        tick += msg.time
        if msg.type == 'note_on' and msg.velocity > 0 and msg.note in PITCH:
            events.append((tick / midi.ticks_per_beat, PITCH[msg.note], msg.velocity))
    if not events:
        return None
    ref = {}
    for d in range(ND):
        v = [e[2] for e in events if e[1] == d]
        if v:
            ref[d] = np.percentile(v, 90)
    events = [e for e in events if e[2] >= GHOST * ref[e[1]]]
    beats = np.array([e[0] for e in events])
    s = swing_point(beats - np.floor(beats))
    hits = [set() for _ in range(ND)]
    for beat, d, _ in events:
        whole = math.floor(beat)
        p = beat - whole
        p = 0.5 * p / s if p < s else 0.5 + 0.5 * (p - s) / (1 - s)
        step = math.floor((whole + p) * 4 + 0.5)
        if step < bars * 16:
            hits[d].add(step)
    return hits


def load(archive):
    z = zipfile.ZipFile(archive)
    rows = sorted(csv.DictReader(io.TextIOWrapper(z.open('groove/info.csv'))), key=lambda r: r['midi_filename'])
    out = []
    for r in rows:
        if r['time_signature'] != '4-4':
            continue
        bars = max(1, round(float(r['duration']) * float(r['bpm']) / 240))
        hits = performance(z.read('groove/' + r['midi_filename']), bars)
        if hits:
            out.append((r['split'], r['beat_type'] == 'fill', bars, hits))
    return out


def mono(hits):
    owner = {}
    for d in reversed(MONO_ORDER):
        for s in hits[d]:
            owner[s] = d
    out = [set() for _ in range(ND)]
    for s, d in owner.items():
        out[d].add(s)
    return out


def samples(perfs):
    # One sample per (window, view, drum present): the drum's VoiceContext and the window's drum set.
    rows, sets = [], []
    for split, fill, bars, hits in perfs:
        views = (hits, mono(hits))
        for nb in WINDOW_BARS:
            if bars < nb:
                continue
            # Fill files end on the fill, so their windows are aligned to the end.
            starts = range(bars - nb, -1, -nb) if fill else range(0, bars - nb + 1, nb)
            for start in starts:
                lo, hi = start * 16, (start + nb) * 16
                for view, weight in enumerate(VIEWS):
                    present = []
                    for d in range(ND):
                        st = [s - lo for s in views[view][d] if lo <= s < hi]
                        if not st:
                            continue
                        steps = np.bincount(np.array(st) % 16, minlength=16).astype(float)
                        late = sum(1 for s in st if s >= nb * 16 - 8)
                        rows.append((split, view, weight, nb, d, steps, len(st) / nb, late / len(st)))
                        present.append(d)
                    sets.append((split, weight, present))
    return rows, sets


def fill_bin(x):
    if x <= 0.001:
        return 0
    if x >= 0.999:
        return FILL_BINS - 1
    return 1 + min(int(x * 5), 4)


def fill_bucket(bars):
    if bars < 1.5:
        return -1
    return 0 if bars < 2.83 else 1 if bars < 5.66 else 2


def rounded(a):
    return np.round(np.asarray(a, dtype=float), 4)


def tables(rows, sets):
    step_counts = np.ones((ND, 16))
    presence = np.ones(ND)
    log_density = []
    fill_counts = np.ones((len(FILL_BARS), ND, FILL_BINS))
    grid = DENSITY_MIN + DENSITY_STEP * np.arange(DENSITY_POINTS)
    span = DENSITY_STEP * (DENSITY_POINTS - 1)
    for d in range(ND):
        mine = [r for r in rows if r[4] == d]
        w = np.array([r[2] for r in mine])
        for r in mine:
            step_counts[d] += r[2] * r[5]
            if r[3] > 1:
                fill_counts[fill_bucket(r[3]), d, fill_bin(r[7])] += r[2]
        presence[d] += w.sum()
        x = np.log2(np.array([r[6] for r in mine]))
        k = np.exp(-0.5 * ((grid[:, None] - x[None, :]) / DENSITY_BANDWIDTH) ** 2) / (DENSITY_BANDWIDTH * math.sqrt(2 * math.pi))
        kde = (k * w).sum(axis=1) / w.sum()
        log_density.append(np.log(0.98 * kde + 0.02 / span))

    total, single, joint = 0.0, np.zeros(ND), np.zeros((ND, ND))
    for _, w, present in sets:
        total += w
        for a in present:
            single[a] += w
            for b in present:
                joint[a, b] += w
    p = (single + 1) / (total + 2)
    pmi = np.log((joint + PAIR_PSEUDO * np.outer(p, p)) / (total + PAIR_PSEUDO) / np.outer(p, p))
    np.fill_diagonal(pmi, 0)

    return {
        'base': rounded(np.log(presence / presence.sum())),
        'step': rounded(np.log(step_counts / step_counts.sum(axis=1, keepdims=True))),
        'density': rounded(log_density),
        'fill': rounded(np.log(fill_counts / fill_counts.sum(axis=2, keepdims=True))),
        'pair': rounded(pmi),
    }


def features(rows, t):
    # (n, drums, 4): base, step, density and fill log-likelihoods, combined by the fitted weights.
    n = len(rows)
    f = np.zeros((n, ND, 4))
    f[:, :, 0] = t['base']
    f[:, :, 1] = np.array([r[5] / r[3] for r in rows]) @ t['step'].T
    u = np.clip((np.log2([r[6] for r in rows]) - DENSITY_MIN) / DENSITY_STEP, 0, DENSITY_POINTS - 1)
    i = np.minimum(np.floor(u).astype(int), DENSITY_POINTS - 2)
    frac = (u - i)[:, None]
    f[:, :, 2] = (1 - frac) * t['density'][:, i].T + frac * t['density'][:, i + 1].T
    for k, r in enumerate(rows):
        b = fill_bucket(r[3])
        if b >= 0:
            f[k, :, 3] = t['fill'][b, :, fill_bin(r[7])]
    return f


def posterior(f, weights):
    ll = f @ weights
    ll -= ll.max(axis=1, keepdims=True)
    return ll - np.log(np.exp(ll).sum(axis=1, keepdims=True))


def fit(f, y, w):
    # Multinomial logistic regression over a few shared weights: concave, so damped Newton converges.
    idx = np.arange(len(y))

    def objective(th):
        return (w * posterior(f, th)[idx, y]).sum()

    theta = np.full(f.shape[2], 0.5)
    for _ in range(50):
        p = np.exp(posterior(f, theta))
        mean = np.einsum('nd,ndk->nk', p, f)
        grad = (w[:, None] * (f[idx, y] - mean)).sum(axis=0)
        centred = f - mean[:, None, :]
        hess = -np.einsum('n,nd,ndk,ndl->kl', w, p, centred, centred) - 1e-6 * np.eye(len(theta))
        step, now = np.linalg.solve(hess, grad), objective(theta)
        while objective(theta - step) < now and np.abs(step).max() > 1e-9:
            step /= 2
        theta = theta - step
    return np.round(theta, 3)


def report(rows, f, theta, out):
    y = np.array([r[4] for r in rows])
    w = np.array([r[2] for r in rows])
    view = np.array([r[1] for r in rows])
    lp = posterior(f, theta)
    rank = (lp > lp[np.arange(len(y)), y][:, None]).sum(axis=1)
    truth = lp[np.arange(len(y)), y]
    print(f'held-out (test split): {len(rows)} drum parts; base rate alone: top-1 {np.bincount(y).max() / len(y):.3f}',
          file=out)
    for name, m in (('full kit', view == 0), ('mouth   ', view == 1), ('both    ', view >= 0)):
        print(f'  {name}  top-1 {np.mean(rank[m] == 0):.3f}  top-2 {np.mean(rank[m] <= 1):.3f}'
              f'  mean log P(true) {np.mean(truth[m]):.2f}', file=out)
    for nb in WINDOW_BARS:
        m = np.array([r[3] == nb for r in rows])
        print(f'  {nb} bar{"s" if nb > 1 else " "}    top-1 {np.mean(rank[m] == 0):.3f}  top-2 {np.mean(rank[m] <= 1):.3f}',
              file=out)
    print('  per drum (top-1, top-2, n):', file=out)
    for d in range(ND):
        m = y == d
        print(f'    {DRUMS[d]:<9} {np.mean(rank[m] == 0):.3f} {np.mean(rank[m] <= 1):.3f} {m.sum()}', file=out)
    conf = np.exp(lp.max(axis=1))
    edges = np.linspace(0, 1, 11)
    ece = 0.0
    for a, b in zip(edges[:-1], edges[1:]):
        m = (conf >= a) & (conf < b)
        if m.any():
            ece += w[m].sum() / w.sum() * abs(np.average(rank[m] == 0, weights=w[m]) - np.average(conf[m], weights=w[m]))
    best_other = np.where(rank == 0, np.sort(lp, axis=1)[:, -2], lp.max(axis=1))
    print(f'  calibration error of top-1 confidence {ece:.3f}', file=out)
    print(f'  score of true drum: median {np.median(truth):.2f}, 10th pct {np.percentile(truth, 10):.2f}', file=out)
    print(f'  margin true - best other: median {np.median(truth - best_other):.2f}', file=out)
    print(f'  all scores: median {np.median(lp):.2f}, 1st pct {np.percentile(lp, 1):.2f}, min {lp.min():.2f}', file=out)


def emit(path, t, theta, counts):
    def arr(a):
        a = np.asarray(a)
        if a.ndim == 1:
            return '{' + ', '.join(f'{x + 0.0:.4f}f' for x in a) + '}'
        return '{' + ', '.join(arr(x) for x in a) + '}'

    lines = [
        '// Generated by tools/prior-builder/build_prior.py from the Groove MIDI Dataset v1.0.0 (CC BY 4.0,',
        '// Gillick et al. 2019), train split: ' + counts + '. Do not edit.',
        '#pragma once',
        '',
        'namespace beatbox::prior_tables {',
        '',
        f'inline constexpr int kDensityPoints = {DENSITY_POINTS};',
        f'inline constexpr float kDensityMin = {DENSITY_MIN:.1f}f;',
        f'inline constexpr float kDensityStep = {DENSITY_STEP:.1f}f;',
        f'inline constexpr int kFillBins = {FILL_BINS};',
        f'inline constexpr int kFillBuckets = {len(FILL_BARS)};',
        '',
        f'inline constexpr float kBaseWeight = {theta[0]:.3f}f;',
        f'inline constexpr float kStepWeight = {theta[1]:.3f}f;',
        f'inline constexpr float kDensityWeight = {theta[2]:.3f}f;',
        f'inline constexpr float kFillWeight = {theta[3]:.3f}f;',
        '',
        f'inline constexpr float kBaseLog[{ND}] = {arr(t["base"])};',
        f'inline constexpr float kStepLog[{ND}][16] = {arr(t["step"])};',
        f'inline constexpr float kDensityLog[{ND}][kDensityPoints] = {arr(t["density"])};',
        f'inline constexpr float kFillLog[kFillBuckets][{ND}][kFillBins] = {arr(t["fill"])};',
        f'inline constexpr float kPairLog[{ND}][{ND}] = {arr(t["pair"])};',
        '',
        '}',
        '',
    ]
    with open(path, 'w', newline='\n') as f:
        f.write('\n'.join(lines))


def main():
    here = os.path.dirname(os.path.abspath(__file__))
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--cache', default=os.path.join(os.path.expanduser('~'), '.cache', 'beatbox-prior'),
                    help='where the dataset archive is downloaded')
    ap.add_argument('--out', default=os.path.join(here, '..', '..', 'core', 'src', 'prior', 'prior_tables.h'))
    args = ap.parse_args()

    perfs = load(fetch(args.cache))
    rows, sets = samples(perfs)
    split = {s: [r for r in rows if r[0] == s] for s in ('train', 'validation', 'test')}
    t = tables(split['train'], [s for s in sets if s[0] == 'train'])

    val = split['validation']
    theta = fit(features(val, t), np.array([r[4] for r in val]), np.array([r[2] for r in val]))
    print('weights (base, step, density, fill):', theta)

    test = split['test']
    report(test, features(test, t), theta, sys.stdout)

    n_perf = sum(1 for p in perfs if p[0] == 'train')
    emit(os.path.normpath(args.out), t, theta, f'{n_perf} performances')
    print('wrote', os.path.normpath(args.out))


if __name__ == '__main__':
    main()
