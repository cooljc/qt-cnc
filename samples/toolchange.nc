(qt-cnc sample: two tools, to try tool changes against the simulator)
(T1 D=6 - 6mm flat end mill)
(T2 D=3 - 3mm flat end mill)
G21 G90 G94
T1 M6
S12000 M3
G0 Z5
(Pocket outline with T1)
G0 X10 Y10
G1 Z-1 F300
G1 X50 F800
G1 Y40
G1 X10
G1 Y10
G0 Z5
M5
(Engrave a cross with T2)
T2 M6
S16000 M3
G0 X20 Y20
G1 Z-0.5 F200
G1 X40 F600
G0 Z5
G0 X30 Y15
G1 Z-0.5 F200
G1 Y35 F600
G0 Z5
M5
G0 X0 Y0
M30
