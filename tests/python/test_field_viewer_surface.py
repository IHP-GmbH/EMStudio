"""Visible surface: drop coincident face pairs between Elmer discontinuous bodies."""

import os
import sys

import numpy as np
import pyvista as pv
import pytest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", "..", "scripts"))
pytest.importorskip("pyvistaqt")
from field_viewer import _outer_surface, _visible_surface  # noqa: E402


def two_bodies():
    """Two 2x2x2-cell blocks touching at x = 2, each with its own interface nodes."""
    left = pv.ImageData(dimensions=(3, 3, 3), spacing=(1.0, 1.0, 1.0)).cast_to_unstructured_grid().triangulate()
    right = left.reflect((1, 0, 0), point=(2, 0, 0))
    left.cell_data["GeometryIds"] = np.full(left.n_cells, 1)
    right.cell_data["GeometryIds"] = np.full(right.n_cells, 2)
    mesh = pv.merge([left, right], merge_points=False)
    mesh.point_data["temperature"] = mesh.points[:, 0]
    return mesh


def interface_faces(surface):
    centers = surface.cell_centers().points
    return int(np.sum(np.isclose(centers[:, 0], 2.0)))


def test_interface_pairs_are_dropped():
    mesh = two_bodies()
    raw = _outer_surface(mesh).triangulate()
    assert interface_faces(raw) == 16
    visible = _visible_surface(mesh)
    assert interface_faces(visible) == 0
    assert visible.n_cells == raw.n_cells - 16
    assert "temperature" in visible.point_data
    assert set(np.unique(visible.cell_data["GeometryIds"])) == {1, 2}


def test_clip_just_beside_an_interface_shows_only_the_cut_face():
    mesh = two_bodies()
    clipped = mesh.clip(normal=(1, 0, 0), origin=(2.0 + 1e-9, 0, 0))
    visible = _visible_surface(clipped)
    near = np.abs(visible.cell_centers().points[:, 0] - 2.0) < 1e-6
    assert near.any()
    area = visible.extract_cells(np.flatnonzero(near)).compute_cell_sizes()["Area"].sum()
    assert np.isclose(area, 4.0)


def test_boundary_elements_cut_no_hole():
    block = pv.ImageData(dimensions=(3, 3, 3), spacing=(1.0, 1.0, 1.0)).cast_to_unstructured_grid().triangulate()
    block.cell_data["GeometryIds"] = np.full(block.n_cells, 1)
    bottom = _outer_surface(block).triangulate()
    bottom = bottom.extract_cells(np.flatnonzero(np.isclose(bottom.cell_centers().points[:, 2], 0.0)))
    bottom.cell_data["GeometryIds"] = np.full(bottom.n_cells, 101)
    mesh = pv.merge([block, bottom], merge_points=False)
    visible = _visible_surface(mesh)
    assert visible.n_cells == _outer_surface(block).triangulate().n_cells
    floor = np.isclose(visible.cell_centers().points[:, 2], 0.0)
    assert np.isclose(visible.extract_cells(np.flatnonzero(floor)).compute_cell_sizes()["Area"].sum(), 4.0)
    assert set(np.unique(visible.cell_data["GeometryIds"])) == {1}


def test_single_body_and_slices_are_unchanged():
    block = pv.ImageData(dimensions=(3, 3, 3)).cast_to_unstructured_grid().triangulate()
    assert _visible_surface(block).n_cells == _outer_surface(block).triangulate().n_cells
    plane = block.slice(normal=(0, 0, 1))
    assert _visible_surface(plane) is plane
