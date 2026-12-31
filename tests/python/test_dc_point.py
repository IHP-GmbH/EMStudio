"""DC extrapolation and feeder phase in scripts/combine_extend_snp.py.

Run: python -m pytest tests/python/test_dc_point.py
Needs numpy, pytest and scikit-rf.
"""

import ast
import os

import numpy as np
import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "..", "scripts", "combine_extend_snp.py")


def functions_from_script(*names):
    rf = pytest.importorskip("skrf")
    with open(SCRIPT, encoding="utf-8") as f:
        tree = ast.parse(f.read())
    tree.body = [node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name in names]
    namespace = {"np": np, "rf": rf}
    exec(compile(tree, SCRIPT, "exec"), namespace)
    return namespace


def lc_network(freq_hz):
    rf = pytest.importorskip("skrf")
    w = 2 * np.pi * freq_hz
    z, y = 1j * w * 1e-9, 1j * w * 100e-15
    abcd = np.array([[1 + z * y, z], [y * (2 + z * y), 1 + z * y]]).transpose(2, 0, 1)
    return rf.network.a2s(abcd)


def test_dc_point_keeps_the_simulated_frequencies():
    rf = pytest.importorskip("skrf")
    ns = functions_from_script("network_with_dc_point")
    freq = np.concatenate([[0.01, 0.02], np.arange(2, 201, 2)]) * 1e9
    nw = rf.Network(frequency=rf.Frequency.from_f(freq / 1e9, unit="GHz"), s=lc_network(freq), z0=50)
    dc = ns["network_with_dc_point"](nw)
    assert dc.f[0] == 0
    assert len(dc.f) == len(freq) + 1
    assert np.allclose(dc.f[1:], freq)
    assert np.allclose(dc.s[1:], nw.s)
    assert np.allclose(dc.s[0].imag, 0, atol=1e-12)


def test_feeder_uses_the_free_space_propagation_constant():
    with open(SCRIPT, encoding="utf-8") as f:
        source = f.read()
    assert "gamma=1j * 2 * np.pi * freq.f / 299792458" in source
    assert "DefinedGammaZ0(frequency=freq, z0=z0)" not in source
