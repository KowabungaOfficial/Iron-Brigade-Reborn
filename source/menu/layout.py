# four rows under the first heading, five under the second, button text sits 33 units below its origin
T1=[172,212,252,292]; T2=[372,412,452,492,532]
ROWS6=[(CHO,173),(TOG,212),(CHO,253),(SLI,295)]+[(TOG,y) for y in T2]+[(BTN,572)]
ROWS7=[(SLI,y+3) for y in T1]+[(CHO,373),(TOG,412)]+[(BTN,435),(BTN,475),(BTN,515)]
OPEN_Y=572
