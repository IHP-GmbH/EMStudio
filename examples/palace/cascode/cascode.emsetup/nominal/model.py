# EMStudio model created by DOOR (emsetup) — cascode (Volker klayout_em_export)
# Layout: full GDS beside this model (ROOM source kept for Door). Cell name must
# match the GDS top, not the LibMan group name "cascode".

start_simulation = False

layout_room = "../../../volker_cascode/cascode.layout.room"
gds_filename = "./cascode.gds"
gds_cellname = "Cascode_DegInd_CBias_Sym_Res_tb"
cellname = "Cascode_DegInd_CBias_Sym_Res_tb"
XML_filename = "./SG13G2_200um_3D_passivation.xml"

settings = {}
settings['unit'] = 1e-6
settings['margin'] = 50
settings['fstart'] = 0e9
settings['fstop'] = 100e9
settings['fstep'] = 2.5e9
settings['purpose'] = [0]
settings['preprocess_gds'] = False
settings['start_simulation'] = False
settings['GdsFile'] = 'cascode.gds'
settings['SubstrateFile'] = 'SG13G2_200um_3D_passivation.xml'
settings['cellname'] = "Cascode_DegInd_CBias_Sym_Res_tb"

# Fill ports / solver settings in EMStudio, then Run.
