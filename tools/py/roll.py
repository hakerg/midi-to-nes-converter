"""Rysuje, co zagrano: u gory MIDI wedlug kanalow, nizej kazdy kanal NES osobno, w kolorze partii.
Uzycie: roll.py <trace.csv> <wynik.png> <od s> <do s>"""
import sys, matplotlib; matplotlib.use('Agg'); import matplotlib.pyplot as plt
src, out, a, b = sys.argv[1], sys.argv[2], float(sys.argv[3]), float(sys.argv[4])
N, V = {}, []
for l in open(src):
    x = l.strip().split(',')
    if x[0] == 'note': N[int(x[1])] = (int(x[2]), int(x[3]), float(x[4]), float(x[5]), int(x[6]), int(x[7]))
    else: V.append((int(x[1]), int(x[2]), float(x[3]), float(x[4])))
col = plt.cm.tab20.colors; names = ['PULSE1', 'PULSE2', 'VRC1', 'VRC2', 'SAW', 'TRIANGLE']
f, ax = plt.subplots(7, 1, figsize=(20, 15), sharex=True, gridspec_kw={'height_ratios': [4] + [1.6] * 6})
seen = {}; played = {i for v, i, s, e in V}
for i, (ch, k, s, e, v, p) in N.items():
    if e < a or s > b: continue
    ax[0].plot([s, e], [k, k], color=col[ch], lw=3 if i in played else 1, solid_capstyle='butt', label=None if ch in seen else 'ch%d p%d' % (ch, p)); seen[ch] = 1
for v, i, s, e in V:
    if e < a or s > b or i not in N: continue
    n = N[i]; ax[v + 1].plot([s, min(e, max(n[3], s + .02))], [n[1]] * 2, color=col[n[0]], lw=4, solid_capstyle='butt')
ax[0].legend(loc='upper right', ncol=10); ax[0].set_xlim(a, b); ax[0].set_ylabel('MIDI (cienkie = pominiete)')
for v in range(6): ax[v + 1].set_ylabel(names[v])
for x in ax: x.grid(alpha=.3)
plt.tight_layout(); plt.savefig(out, dpi=62)
