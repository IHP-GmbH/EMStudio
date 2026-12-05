########################################################################
# D-band balun (Rupok Das) ? conformal 3D passivation, Palace mesh 2 ?m
#
# From Volker Muehlhaus gds2palace_ihp_sg13g2:
#   more_examples/conformal_3D_passivation (README: mesh 2 ?m for design,
#   1 ?m for final; stackup SG13G2_200um_3D_passivation.xml).
#
# Layout File uses the GDS next to this model (not layout.room) so EMStudio
# does not need room_to_gds on open. Sibling palace_balun_mesh{1,2,4}.py
# keep the original mesh variants.
########################################################################
import os, sys, subprocess

from gds2palace import *

script_path = utilities.get_script_path(__file__)
model_basename = utilities.get_basename(__file__)
sim_path = utilities.create_sim_path(script_path, model_basename)

# ========================= workflow settings ==========================
start_simulation = False
# run_command = ['start', 'wsl.exe']  # Windows Subsystem for Linux
run_command = ['./run_sim']         # Linux / WSL

# ===================== input files (EMStudio + gds2palace) ============
# ROOM is the Door/EMStudio default Layout File; companion GDS is materialised on Run.
# Needs a room_to_gds that understands ROOMZ (Door/Room build ? not an old CommonDB binary).
layout_room = "../../Balun_140-170G_RupokDas_with_ports.layout.room"
gds_filename = "./Balun_140-170G_RupokDas_with_ports.gds"
XML_filename = "./SG13G2_200um_3D_passivation.xml"
gds_cellname = 'Balun'
cellname = "Balun_140-170G_RupokDas_with_ports"

settings = {}
settings['unit'] = 1e-06
settings['purpose'] = [0]
settings['GdsFile'] = 'Balun_140-170G_RupokDas_with_ports.gds'
settings['SubstrateFile'] = 'SG13G2_200um_3D_passivation.xml'
settings['preprocess_gds'] = True
# 1 µm leaves Via3/Via4 ~288 polys (preview limit); 10 µm merges arrays for 2D/3D.
settings['merge_polygon_size'] = 10.0
settings['margin'] = 50.0
# Sweep from conformal study (100?200 GHz, 1 GHz step)
settings['fstart'] = 100.0e9
settings['fstop'] = 200.0e9
settings['fstep'] = 1.0e9
# Design mesh (README): 2 ?m; use palace_balun_mesh1.py for 1 ?m final
settings['refined_cellsize'] = 2.0
settings['cells_per_wavelength'] = 10.0
settings['meshsize_max'] = 70.0
settings['adaptive_mesh_iterations'] = 0
settings['cellname'] = "Balun"
settings['variable_overrides'] = {}
settings['refined_cellsize_override'] = [['Metal3', 5.0]]
settings['order'] = 2
settings['boundary'] = ['ABC', 'ABC', 'ABC', 'ABC', 'ABC', 'ABC']
settings['air_around'] = 50.0
settings['no_gui'] = True
settings['start_simulation'] = False


# ===================== port definitions (Metal3 ? TopMetal2 vias) =====
simulation_ports = simulation_setup.all_simulation_ports()
simulation_ports.add_port(simulation_setup.simulation_port(
    portnumber=1, voltage=1.0, port_Z0=50.0, source_layernum=201,
    from_layername='Metal3', to_layername='TopMetal2', direction='Z'))
simulation_ports.add_port(simulation_setup.simulation_port(
    portnumber=2, voltage=1.0, port_Z0=50.0, source_layernum=202,
    from_layername='Metal3', to_layername='TopMetal2', direction='Z'))
simulation_ports.add_port(simulation_setup.simulation_port(
    portnumber=3, voltage=1.0, port_Z0=50.0, source_layernum=203,
    from_layername='Metal3', to_layername='TopMetal2', direction='Z'))

# ================= read stackup and geometries ========================
materials_list, dielectrics_list, metals_list = stackup_reader.read_substrate(
    settings['SubstrateFile'], variable_overrides=settings['variable_overrides'])
layernumbers = metals_list.getlayernumbers()
layernumbers.extend(simulation_ports.portlayers)

allpolygons = gds_reader.read_gds(
    settings['GdsFile'],
    layernumbers,
    cellname=settings['cellname'],
    purposelist=settings['purpose'],
    metals_list=metals_list,
    preprocess=settings['preprocess_gds'],
    merge_polygon_size=settings['merge_polygon_size'],
    gds_boundary_layers=dielectrics_list.get_boundary_layers(),
    mirror=False,
    offset_x=0, offset_y=0,
    layernumber_offset=0)

settings['simulation_ports'] = simulation_ports
settings['materials_list'] = materials_list
settings['dielectrics_list'] = dielectrics_list
settings['metals_list'] = metals_list
settings['layernumbers'] = layernumbers
settings['allpolygons'] = allpolygons
settings['sim_path'] = sim_path
settings['model_basename'] = model_basename

excite_ports = simulation_ports.all_active_excitations()
config_name, data_dir = simulation_setup.create_palace(excite_ports, settings)

utilities.create_run_script(settings['sim_path'])

if start_simulation:
    try:
        os.chdir(sim_path)
        if sys.platform.startswith('linux'):
            os.chmod('run_sim', 0o755)
        subprocess.run(run_command, shell=True)
    except Exception:
        print('Unable to run Palace using command ', run_command)
