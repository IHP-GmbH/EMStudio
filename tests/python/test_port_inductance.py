"""Tests for the port de-embedding in scripts/combine_extend_snp.py: estimated port inductance, and what each port gets.

Run: python -m pytest tests/python/test_port_inductance.py
Needs numpy and pytest; the tests that run the script also need scikit-rf and are skipped without it. The script runs
as soon as it is imported, so the function is taken out of its source.
"""

import ast
import json
import math
import os
import subprocess
import sys

import numpy as np
import pytest

HERE = os.path.dirname(os.path.abspath(__file__))
SCRIPT = os.path.join(HERE, "..", "..", "scripts", "combine_extend_snp.py")
UNIT = 1e-6


def function_from_script(name):
    with open(SCRIPT, encoding="utf-8") as f:
        tree = ast.parse(f.read())
    tree.body = [node for node in tree.body if isinstance(node, ast.FunctionDef) and node.name == name]
    namespace = {"math": math}
    exec(compile(tree, SCRIPT, "exec"), namespace)
    return namespace[name]


flat_strip_inductance = function_from_script("flat_strip_inductance")


def strip_by_integration(length, width, n=20000):
    """The same inductance from its definition, uniform current in a strip without thickness: mu0 / (4 pi width^2) times
    the integral of 1/distance over all pairs of points. Along the strip in closed form, across it numerically."""
    edges = width * np.linspace(0, 1, n + 1)**3             # finer where the two filaments are close
    y = (edges[1:] + edges[:-1]) / 2
    pair = 2 * (length * np.arcsinh(length / y) - np.sqrt(length**2 + y**2) + y)
    return 1e-7 * UNIT * np.sum(2 * (width - y) * pair * np.diff(edges)) / width**2


@pytest.mark.parametrize("length, width", [(10, 1), (7.71, 12), (1, 1), (0.64, 4.96), (1, 20), (1.57, 81.1), (0.54, 122.8)])
def test_inductance_of_a_flat_strip(length, width):
    """narrow and wide ports. The formula used until December 2026 gave 5 pH for the last one, the strip has 0.003"""
    assert flat_strip_inductance(length, width, 0, UNIT) == pytest.approx(strip_by_integration(length, width), rel=2e-3)


def test_a_wider_port_has_less_inductance():
    values = [flat_strip_inductance(1, width, 0, UNIT) for width in (0.1, 1, 3, 10, 30, 100, 1000)]
    assert all(b < a for a, b in zip(values, values[1:])) and values[-1] > 0
    # long and narrow: the known limit 2e-7 l (ln(2 l / w) + 1/2)
    assert flat_strip_inductance(100, 1, 0, UNIT) == pytest.approx(2e-7 * 100e-6 * (np.log(200) + 0.5), rel=0.01)


# ---- the whole script, on made-up Palace results

FREQ = np.array([10.0, 50.0, 100.0])     # GHz
OMEGA = 2 * np.pi * FREQ * 1e9


def z2s(z):
    one = np.eye(z.shape[1])
    return (z / 50 - one) @ np.linalg.inv(z / 50 + one)


def s2z(s):
    one = np.eye(s.shape[1])
    return 50 * np.linalg.inv(one - s) @ (one + s)


def run_script(folder, z, ports):
    """Writes the Z-matrices z as Palace result, runs the script, returns the Z-matrices of the _deembedded file."""
    rf = pytest.importorskip("skrf")
    n = z.shape[1]
    out = folder / "output" / "model"
    out.mkdir(parents=True)
    (folder / "port_information.json").write_text(json.dumps({"unit": UNIT, "name": "model", "ports": ports}))
    s = z2s(z)
    pairs = [(i, j) for j in range(n) for i in range(n)]
    lines = [", ".join(["f (GHz)"] + [f"|S[{i+1}][{j+1}]| (dB), arg(S[{i+1}][{j+1}]) (deg.)" for i, j in pairs])]
    for k, f in enumerate(FREQ):
        lines.append(", ".join([repr(float(f))] + [
            f"{20 * np.log10(abs(s[k, i, j])):.12e}, {np.degrees(np.angle(s[k, i, j])):.12e}" for i, j in pairs]))
    (out / "port-S.csv").write_text("\n".join(lines) + "\n")
    subprocess.run([sys.executable, SCRIPT], cwd=folder, check=True, capture_output=True)
    return s2z(rf.Network(str(out / f"model_deembedded.s{n}p")).s)


def device(n):
    """Z-matrices of a reciprocal n-port, different at each port"""
    base = 20 * np.eye(n) + 5 + np.diag(np.arange(n))
    return base + 1j * OMEGA[:, None, None] * 1e-12 * (10 * np.eye(n) + 3 + 2 * np.diag(np.arange(n)))


def port(number, length=15.0, width=9.0, **more):
    return dict(portnumber=number, Z0=50, length=length, width=width, **more)


def removed_inductance(z_raw, z_deembedded):
    """Series inductance taken out, per port; the rest of the matrix must stay as it is"""
    difference = z_raw - z_deembedded
    per_port = np.diagonal(difference, axis1=1, axis2=2)
    assert np.allclose(difference, per_port[:, :, None] * np.eye(z_raw.shape[1]), atol=1e-5)
    assert np.allclose(per_port.real, 0, atol=1e-5)
    values = per_port.imag / OMEGA[:, None]
    assert np.allclose(values, values[0], rtol=1e-4, atol=1e-17)
    return values[0]


def test_each_port_gets_its_own_inductance(tmp_path):
    """also with the ports in another order in the file. Before, the sum of all values was removed at port 1"""
    sizes = {1: (15.0, 9.0), 2: (5.0, 10.0), 3: (0.54, 122.8)}
    z = device(3)
    found = removed_inductance(z, run_script(tmp_path, z, [port(n, *sizes[n]) for n in (3, 1, 2)]))
    assert found == pytest.approx([flat_strip_inductance(*sizes[n], 0, UNIT) for n in (1, 2, 3)], rel=1e-3)


def test_elements_are_in_parallel_and_other_ports_stay(tmp_path):
    """port 1 has two elements, port 2 is a tube port (stands for a conductor), port 3 has no size"""
    z = device(3)
    ports = [port(1, 15.0, 9.0), port(1, 5.0, 10.0), *[port(2, tube=True)] * 4, dict(portnumber=3, Z0=50)]
    found = removed_inductance(z, run_script(tmp_path, z, ports))
    one, two = flat_strip_inductance(15, 9, 0, UNIT), flat_strip_inductance(5, 10, 0, UNIT)
    assert found == pytest.approx([one * two / (one + two), 0, 0], rel=1e-3, abs=1e-17)


def test_a_feeder_is_removed_at_its_own_port(tmp_path):
    """port 2 of three has a feeder, outside the port inductance: the other ports only lose their inductance"""
    z = device(3)
    ports = [port(1), port(2, feeder_length=2e5), port(3)]
    plain = run_script(tmp_path / "plain", z, [port(1), port(2), port(3)])
    feeder = run_script(tmp_path / "feeder", z, ports)
    ratio = z2s(feeder) / z2s(plain)
    turn = ratio[:, 1, 0]
    assert np.allclose(abs(turn), 1, atol=1e-6) and np.all(abs(turn - 1) > 0.01)
    expected = np.ones_like(ratio)
    expected[:, 1, :] *= turn[:, None]
    expected[:, :, 1] *= turn[:, None]
    assert np.allclose(ratio, expected, atol=1e-5)
