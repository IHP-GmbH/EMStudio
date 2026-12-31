# convert Palace output port-S.csv to Touchstone format, 
# walk through directory and combine all excitation

# new version for new Palace output that creates multi excitations in one common output file
# updated 19-Oct-2025 Mue: support more than 9 ports
# updated 08-Nov-2025 Mue: added evaluation for optional port impedance file port_information.json that is created by new gds2palace code
# updated 13-Nov-2025 Mue: added simple de-embedding of parasitic port inductance (flat ribbon calculation)
# updated 26-Nov-2025 Mue: also read Elmer FEM files
# updated 10-Sep-2026: optional feeder de-embed via negative TL (feeder_length in port_information.json)
# updated 28-Dec-2026: estimated port inductance: exact formula for a flat strip. The old one was only right for narrow
#   ports and far too large for ports much wider than long (width 10 x length: 3 times)
# updated 28-Dec-2026: port de-embedding: each port gets its own inductance and feeder (before, all were in series at
#   port 1), elements of one port are in parallel, tube ports keep their inductance (as in gds2palace)
# updated 31-Dec-2026: DC extrapolation keeps the simulated frequency points; feeder lines use the real propagation constant

import os,re, json, math
import skrf as rf
from   skrf.circuit import Circuit
import numpy as np


def todb(x):
    return 20 * np.log10(np.abs(x))

def toangle(x):
    return -np.degrees(np.angle(x))


def parse_elmer_results(found_filename, freq, S_dB, S_arg):
    freq_unit = 'GHz'

    names_filename = found_filename
    data_filename  = names_filename.replace('.names','')

    # Parse column names
    column_names = []
    with open(names_filename, 'r') as namesfile:
        for line in namesfile:
            if ':' in line and line.strip()[0].isdigit():
                parts = line.split(':')
                if len(parts) >= 3:
                    name = parts[2].strip()
                    column_names.append(name)

    cmf_names = [name for name in column_names if name.startswith("cmf")]
    count_cmf = len(cmf_names)
    num_ports = int(math.sqrt(count_cmf/2))

    # find column with frequency
    omega_column = column_names.index('angular frequency')
    
    # find column with re{S11}
    if 'cmf 11' in column_names:
        re_s11_column = column_names.index('cmf 11')
    else:
        re_s11_column = column_names.index('cmf 1 1')


    # find column with im{S11}
    if 'cmf im 11' in column_names:
        im_s11_column = column_names.index('cmf im 11')
    else:
        im_s11_column = column_names.index('cmf im 1 1')


    if re_s11_column+num_ports**2 != im_s11_column:
        print('Incorrect number of values in data file, does not match port count') 
        exit(1)


    # read data file
    data = np.loadtxt(data_filename)

    if data.ndim==2:
        # we have multiple frequencies
        omegalist = data[:, omega_column]
    else:
        # we have only one freqiency point
        omegalist = [data[omega_column]]
    for omega in omegalist:
        freq.append(omega / (1e9*2*math.pi))


    # -------------------------
    # Build S-matrices
    # -------------------------

    # loop over frequencies
    numfreq = len(omegalist)
    for f_index in range(numfreq):
        dB = {}
        arg = {}
        for m in range(num_ports):
            for n in range(num_ports):
                key = str(m+1) + ' ' + str(n+1)
                data_offset = m*num_ports + n
                if data.ndim==2:
                    # more than 1 frequency point
                    real_part = data[f_index, re_s11_column + data_offset]
                    imag_part = data[f_index, im_s11_column + data_offset]
                else:
                    # single frequency data    
                    real_part = data[re_s11_column + data_offset]
                    imag_part = data[im_s11_column + data_offset]

                Smn = real_part + 1j * imag_part
                dB[key] = todb(Smn)
                arg[key] = toangle(Smn)

        S_dB.append(dB)
        S_arg.append(arg)

    # set unit GHz
    freq_unit = 'GHz'

    return num_ports, freq_unit      


def parse_palace_csv (input_filename, freq, S_dB, S_arg):
    params = []

    with open(input_filename) as input_file:
        for line in input_file:
            aline = line.rstrip()
            aline = aline.replace(",","")
            aline = aline.replace("(dB)","")
            aline = aline.replace("(deg.)","")

            dB = {}
            arg = {}

            # check if we have the header line
            if 'Hz)' in aline:
                # get unit from header line
                items = aline.split()
                freq_unit = re.sub('[()]', '', items[1])

                # find what parameters we have in this line
                # items are like this:      |S[1][1]| arg(S[1][1])

                num_ports = 0

                for item in items:
                    if '|' in item:
                        Sxx = item.replace('|S', '')
                        Sxx = Sxx.replace('|', '')
                        # Sxx is like this: [1][1]'
                        Sxx = Sxx.replace('][', ' ')
                        # Sxx is like this: [1 1]
                        Sxx = Sxx.replace('[', '')
                        Sxx = Sxx.replace(']', '')
                        # Sxx is like this: 1 1
                        params.append(str(Sxx))

                        # get port indices a and b from Sxx
                        splitted = Sxx.split()
                        a = int(splitted [0])
                        b = int(splitted [1])
                        num_ports = max(num_ports,a,b)

                print('Number of ports: ', num_ports)

            else:
                # process data line
                items = aline.split()
                f = items[0]
                for param in params:
                    dB_index = 2*params.index(param) + 1
                    arg_index = dB_index+1

                    dB[param] = items[dB_index]
                    arg[param] = items[arg_index]

                    # do we already have the frequency point?
                    if f in freq:
                        f_index = freq.index(f)
                        dB_dict = S_dB[f_index]
                        arg_dict = S_arg[f_index]

                        dB_dict[param] = items[dB_index]
                        arg_dict[param] = items[arg_index]

                    else:
                        freq.append(f)
                        S_dB.append(dB)
                        S_arg.append(arg)

    input_file.close()  
    return num_ports, freq_unit      

# ---------------------------

def traverse_directories(path, level=0):
    try:
        items_in_path = os.listdir(path)
        for item in items_in_path:
            item_path = os.path.join(path, item)

            if os.path.isdir(item_path):
                traverse_directories(item_path, level + 1)
            elif item=='port-S.csv':
                found_datafiles.append(item_path)
            elif item=='scalar_results.names':
                found_datafiles.append(item_path)

    except PermissionError:
        print(item +  "[Permission Denied]")
    except FileNotFoundError:
        print(item +  "[Not Found]")

# ----------------------

# extrapolate down to DC

def write_touchstone(ntwk, out_filename, skrf_comment):
    """Write Touchstone in dB. Ports with different real impedances keep one R value per port."""
    z0 = ntwk.z0[0]
    if np.allclose(ntwk.z0, z0[0]):
        ntwk.write_touchstone(out_filename, skrf_comment=skrf_comment, form='db', write_noise=True)
        return
    if not np.allclose(ntwk.z0, z0) or np.any(np.abs(z0.imag) > 0):
        raise ValueError('port impedances that change with frequency or are complex cannot be written to a '
                         'Touchstone file with one impedance per port')
    one_impedance = ntwk.copy()
    one_impedance.z0 = z0[0]        # label only: the S-parameters are not renormalized
    one_impedance.write_touchstone(out_filename, skrf_comment=skrf_comment, form='db', write_noise=True)
    with open(out_filename, 'r') as f:
        lines = f.readlines()
    option_lines = [n for n, line in enumerate(lines) if line.startswith('#')]
    head, found, _ = lines[option_lines[0]].rstrip().rpartition(' R ')
    if len(option_lines) != 1 or not found:
        raise ValueError(f'unexpected option line in {out_filename}')
    lines[option_lines[0]] = head + ' R ' + ' '.join(f'{value.real:g}' for value in z0) + '\n'
    with open(out_filename, 'w') as f:
        f.writelines(lines)


def network_with_dc_point(nw):
    """Return the network with a 0 Hz point in front of the unchanged simulated data.

    The 0 Hz value is extrapolated from the first two frequencies, linear in magnitude
    and unwrapped phase, and its imaginary part is dropped. scikit-rf's
    extrapolate_to_dc() is not used: it also resamples the whole sweep onto a uniform grid.
    """
    if nw.f[0] == 0:
        return nw.copy()
    s2, f2 = nw.s[:2], nw.f[:2]
    mag, rad = np.abs(s2), np.unwrap(np.angle(s2), axis=0)
    t = -f2[0] / (f2[1] - f2[0])
    dc = ((mag[0] + t * (mag[1] - mag[0])) * np.exp(1j * (rad[0] + t * (rad[1] - rad[0])))).real
    return rf.Network(frequency=rf.Frequency.from_f(np.insert(nw.frequency.f_scaled, 0, 0.0), unit=nw.frequency.unit),
                      s=np.insert(nw.s, 0, dc, axis=0), z0=np.insert(nw.z0, 0, nw.z0[0], axis=0))


def extrapolate_to_DC (snp_filename):
    nw = rf.Network(snp_filename)

    returnval = ''
    # check if we have point below 1 GHz, otherwise exit
    if nw.frequency.npoints > 20:
        if nw.frequency.start <= 1e9:
            extrapolated = network_with_dc_point(nw)
            filename, file_extension = os.path.splitext(snp_filename)
            out_filename = filename + '_dc' # without extension; write_touchstone adds it
            write_touchstone(extrapolated, out_filename, skrf_comment='DC point added by extrapolation')
            returnval = out_filename
            print('Created file with DC extrapolation: ', out_filename,'\n')
        else:
            print('No data at low frequency, skipping DC extrapolation')    
    else:
        print('Skipping DC extrapolation, not enough frequency points')    
    # return empty string or filename of DC extrapolated data
    return returnval

# ----------------------

# optional de-embdedding of port inductance 

def flat_strip_inductance(length, width, thickness, unit):
    """
       Partial self-inductance in H of a flat strip with uniform current, for any ratio of length to width:
       A. E. Ruehli, "Inductance Calculations in a Complex Integrated Circuit Environment", IBM Journal of Research and
       Development, vol. 16, no. 5, pp. 470-481, 1972 (strip without thickness; a small one is added to the width).
       Until December 2026: Terman's formula for a long ribbon, 0.5 + 0.2235*width/length instead of the terms below.
       It is right for narrow strips only: 3 times too large for width = 10 x length, 80 times for 50 x length.
    """
    u = length / (width + thickness)
    return 2e-7 * length * unit * (math.asinh(u) + u * math.asinh(1/u) + (u**3 + 1 - (1 + u*u)**1.5) / (3*u))



def port_deembedding (snp_filename, port_info_available, port_info_data):
    """De-embed lumped port parasitics and optional feeders.

    Always (when geometry is present): cascade negative series L from the vertical
    port sheet size (via height × width) — existing gds2palace behaviour.

    Optional per-port fields in port_information.json:
      feeder_length  — lead length in the same unit as port_information["unit"]
                       (µm when unit=1e-6), from port footprint to DUT edge
      feeder_z0      — TL impedance for the lead (default: port Z0)
      feeder_er      — effective permittivity for phase velocity (default: 1.0);
                       electrical length = physical * sqrt(feeder_er)

    Feeders are removed after port L (outer via first, then move the reference
    plane along the lead toward the DUT).
    """
    if port_info_available:
        print('Port de-embedding based on port geometry data')
        unit = port_info_data.get("unit", 1e-6) # default dimension is micron 

        # calculate parasitic port inductance for all ports
        Lport = {}
        # tube ports (via port shape drawn with area) stand for a real conductor, e.g. a copper pillar:
        # their inductance belongs to the result and is not removed
        tube_ports = set()
        feeder_by_port = {}
        portlist = port_info_data["ports"]
        for port in portlist:
            portnum = port.get("portnumber", None)    
            length  = port.get("length", None)
            width   = port.get("width", None)
            if port.get("tube", False):
                tube_ports.add(str(portnum))
            elif (length is not None) and (width is not None) and (portnum is not None):
                thickness = 0 # Palace ports are 2D sheets with no thickness
                L = flat_strip_inductance(length, width, thickness, unit)
                # store into dict for this port number, just in case the port numbers in the file are in wrong sorting order;
                # a multielement port has one entry per element: the elements are in parallel, so are their inductances
                if str(portnum) in Lport:
                    L = 1.0 / (1.0 / Lport[str(portnum)] + 1.0 / L)
                Lport[str(portnum)]=L

            if portnum is not None and port.get("feeder_length") is not None:
                feeder_by_port[str(portnum)] = {
                    "length": float(port["feeder_length"]),
                    "z0": float(port.get("feeder_z0", port.get("Z0", 50))),
                    "er": float(port.get("feeder_er", 1.0)),
                }

        # load SnP data and apply negative series L at each port
        ntwk  = rf.Network(snp_filename)
        freq = ntwk.frequency

        # Create a Media object (needed for Media.inductor)
        media = rf.media.DefinedGammaZ0(frequency=freq, z0=50)

        # Build the de-embedding circuit with explicit, named connections:
        # external port n -- negative feeder TL (optional) -- negative series L -- simulated port n
        # Chaining skrf connect() instead renumbers the remaining ports on every call (it put the L values and
        # feeders of all ports at port 1 before). The values are looked up by port number.
        simulated = ntwk.copy()
        simulated.name = 'simulated'
        connections = []
        for n in range(ntwk.nports):
            key = str(n+1)
            node = (simulated, n)

            if key in Lport:
                L = -Lport[key]
                print(f'Cascading L= {L*1e12:.2f} pH at port {n+1}')
                inductor = media.inductor(L=L, name=f'L{n+1}')
                connections.append([(inductor, 1), node])
                node = (inductor, 0)
            elif key in tube_ports:
                print(f'Port {n+1} is a tube port that stands for a conductor, no port L removed')
            else:
                print(f'No geometry data for port {n+1}, no port L removed')

            # Optional: cascade negative TL for the feeder (reference plane → DUT)
            if key in feeder_by_port:
                fd = feeder_by_port[key]
                phys_m = fd["length"] * unit
                er = max(fd["er"], 1e-6)
                elec_m = phys_m * math.sqrt(er)
                z0 = fd["z0"] if fd["z0"] > 0 else 50.0
                # feeder_er is already in elec_m; gamma is the free-space propagation constant.
                media_f = rf.media.DefinedGammaZ0(
                    frequency=freq, z0=z0, gamma=1j * 2 * np.pi * freq.f / 299792458)
                print(f'Cascading feeder line L={fd["length"]:.3f} (unit) '
                      f'er_eff={er:.3f} elec={elec_m*1e6:.2f} um, Z0={z0:g} Ohm at port {n+1}')
                line = media_f.line(d=-elec_m, unit='m', name=f'TL{n+1}')
                connections.append([(line, 1), node])
                node = (line, 0)

            port = Circuit.Port(freq, name=f'P{n+1}', z0=ntwk.z0[:, n])
            connections.append([(port, 0), node])
        ntwk = Circuit(connections).network
        if not np.allclose(ntwk.z0, ntwk.z0[0, 0]):
            # scikit-rf writes Touchstone files with one reference impedance only
            print('Ports have different impedances, de-embedded file is written with 50 Ohm for all ports')
            ntwk.renormalize(50)

        filename, file_extension = os.path.splitext(snp_filename)
        out_filename = filename + '_deembedded' # without extension
        comment = 'De-embedded: negative port L'
        if feeder_by_port:
            comment += ' + negative feeder TL'
        ntwk.write_touchstone(out_filename, skrf_comment=comment, form='db', write_noise=True)
        print('Created file with de-embedding: ', out_filename,'\n')
    else:
        print('Skipping port de-embedding, not port geometry information available')    



workdir = os.getcwd()
found_datafiles = []

# work recursively through directories
traverse_directories(workdir)

# evaluate the found data files
for found_filename in found_datafiles:
    # print(str(f))

    # Before we evaluate S-parameters, also check if we have a file port_information.json
    port_info_available = False
    # Get the directory two levels up
    two_up_dir = os.path.abspath(os.path.join(os.path.dirname(found_filename), "..", ".."))
    # Possible full filename for port_information.json
    port_info_filename = os.path.join(two_up_dir, "port_information.json")
    
    # Check if it exists
    if not os.path.isfile(port_info_filename):
        # let's try one level above
        one_up_dir = os.path.abspath(os.path.join(os.path.dirname(found_filename), ".."))
        # Possible full filename for port_information.json
        port_info_filename = os.path.join(one_up_dir, "port_information.json")

    # If we found the port file one or two levels above
    if os.path.isfile(port_info_filename):
        print(f"Found extra file with port information: {port_info_filename}")

        # Load the JSON data
        with open(port_info_filename, "r") as f:
            port_info_data = json.load(f)

        # Extract all Z0 values
        Z0_values = [port["Z0"] for port in port_info_data.get("ports", []) if "Z0" in port]
        print("Port Z0 values found:", Z0_values)

        Z0_string = str(Z0_values[0])
        for Z in Z0_values:
            if Z != Z0_values[0]:
                Z0_string = Z0_string + ' ' + str(Z)
        # If string is filled, we have a Z0 parameter for Touchstone header line. 
        # For mixed port impedance, we have multiple values there
        port_info_available = True
        print("Port impedance for Touchstone header: ", Z0_string)

        # We might also get the model basename from the port information file. 
        # This can be useful for Elmer files where the output file and directory 
        # name is always "mesh"
        modelname_from_portinfo = port_info_data.get("name", "")

    else:
        Z0_string = "50"       # default 
        modelname_from_portinfo = ""


    # data file items
    freq = []
    S_dB = []
    S_arg = []
    freq_unit = ''
    num_ports = 0

    if 'port-S.csv' in found_filename:
        # Palace
        num_ports, freq_unit = parse_palace_csv(found_filename, freq, S_dB, S_arg)
    elif 'scalar_results' in found_filename:
        # Elmer
        num_ports, freq_unit = parse_elmer_results(found_filename, freq, S_dB, S_arg)
    else:
        print('Invalid file, exit')    
        exit(1)

    data_lines = []
    
    for frequency in freq:
        # line = str(frequency) 

        index = freq.index(frequency)
        data_line = [frequency]

        for i in range(1,num_ports+1):
            for j in range(1, num_ports+1):

                # special case 2-port data: the output is S11 S21 S12 S22 
                if num_ports==2:
                    param = str(j) + ' ' + str(i)
                else: 
                    param = str(i) + ' ' + str(j)

                found_params = S_dB[index].keys()
                # assume that we also have phase data then
                if param in found_params:
                    Sij_dB  = S_dB[index].get(param)
                    Sij_arg = S_arg[index].get(param)
                else:
                    Sij_dB  = 0.0
                    Sij_arg = 0.0
                # write Sij data
                data_line.append (Sij_dB)
                data_line.append( Sij_arg)
        
        data_lines.append(data_line)

    # sort data_lines by frequency (first value)
    data_lines.sort(key=lambda x:float(x[0]))

    # get directory where port-S.csv file is stored
    data_path = os.path.dirname(found_filename)
    output_path = data_path

    # get name of parent diretory, so that we can use it as filename for output 
    splitpath =  os.path.split(data_path)
    parentname = splitpath[1]
    
    # for Elmer, parent name might be "mesh", then we can try to get meaningful name 
    # from port information file
    if parentname == 'mesh' and modelname_from_portinfo != '':
        parentname = modelname_from_portinfo

     
    output_filename = parentname + '.s' + str(num_ports) + 'p'   
    output_filename = os.path.join(output_path, output_filename)


    output_file = open(output_filename, "w") 
    # write Touchstone header line
    output_file.write(f"#  {freq_unit.upper()} S DB R {Z0_string}\n")

    for data_line in data_lines:
        line = ''
        for value in data_line:
            line = line + ' ' + str(value)
        output_file.write(line + "\n")

    output_file.close() 
    print('Created combined S-parameter file for ', num_ports, 'ports, filename: ', output_filename)

    if not port_info_available:
        print('NOTE: Port impedance not listed in Palace file, assuming 50 Ohm!')
        print('      If required, you can change that value in Touchstone file header!\n')

    # try DC extrapolation
    dc_extrapolated_filename = extrapolate_to_DC(output_filename)

    # try port-deembedding of port geometry information is available
    if port_info_available: 
        port_deembedding (output_filename, port_info_available, port_info_data)
        if dc_extrapolated_filename != '':
            # we need to add file extension
            fn = dc_extrapolated_filename + '.s' + str(num_ports) + 'p'
            if os.path.isfile(fn):
                port_deembedding (fn, port_info_available, port_info_data)
       
