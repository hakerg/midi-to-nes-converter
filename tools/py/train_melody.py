"""Uczy wagi ChannelAnalyzer: softmax po kanalach, etykieta = kanal podpisany "melody"/"vocal".
Uzycie: train_melody.py <train.bin> <test.bin> <src/router/MelodyWeights.inc>   (pliki z `evaluate --dump`)"""
import sys
import numpy as np, torch
F, FAM = 14, 16
torch.manual_seed(0); torch.set_num_threads(8)

def load(p):
    a = np.fromfile(p, np.float32).reshape(-1, 2 + 16 * (2 + F))
    song, y = a[:, 0].astype(int), a[:, 1].astype(int); c = a[:, 2:].reshape(-1, 16, 2 + F)
    w = 1.0 / np.bincount(song)[song]          # kazdy utwor wazy tyle samo
    return [torch.tensor(v) for v in (c[:, :, 0] > 0, c[:, :, 1].astype(int), c[:, :, 2:], y, (w / w.sum()).astype(np.float32))]

def logits(on, fam, x, w, b): return (x @ w + b[fam]).masked_fill(~on, -1e9)
def acc(d, w, b): return float((d[4] * (logits(*d[:3], w, b).argmax(1) == d[3])).sum())

tr, te = load(sys.argv[1]), load(sys.argv[2])
for l2 in (1e-3, 3e-3, 1e-2):
    w, b = torch.zeros(F, requires_grad=True), torch.zeros(FAM, requires_grad=True)
    o = torch.optim.LBFGS([w, b], max_iter=200)
    def step():
        o.zero_grad(); lp = torch.log_softmax(logits(*tr[:3], w, b), 1)
        l = -(tr[4] * lp.gather(1, tr[3][:, None])[:, 0]).sum() + l2 * ((w ** 2).sum() + (b ** 2).sum()); l.backward(); return l
    o.step(step)
    print('l2 %g  trafnosc: nauka %.3f  test %.3f' % (l2, acc(tr, w, b), acc(te, w, b)))
    if l2 == 3e-3: keep = w.detach().numpy(), b.detach().numpy()
fmt = lambda v: ', '.join('%.3ff' % x for x in v)
open(sys.argv[3], 'w', encoding='utf-8', newline='\n').write(
    '    // Wyuczone przez tools/py/train_melody.py\n    static constexpr std::array<float, FEATURES> WEIGHTS = {%s};\n'
    '    static constexpr std::array<float, 16> PRIOR = {%s};\n' % (fmt(keep[0]), fmt(keep[1])))
print(fmt(keep[0])); print(fmt(keep[1]))
