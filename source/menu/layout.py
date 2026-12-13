# pages 6 and 7: four rows under each heading, then a button; button text sits 33 units below its origin
T1=[172,212,252,292]; T2=[372,412,452,492,532]
ROWS6=[(CHO,173),(TOG,212),(TOG,252),(CHO,293)]+[(CHO,373),(SLI,415),(TOG,452),(TOG,492)]+[(BTN,532)]
ROWS7=[(SLI,y+3) for y in T1]+[(TOG,372),(TOG,412),(CHO,453),(TOG,492)]+[(BTN,532)]
ROWS8=[(BTN,157),(BTN,197),(BTN,237)]
OPEN_Y=572
# page 1 (Settings & Controls): controller sensitivity under FOV; the rows below it move down (menu.py, page1Rows)
PAD_Y=336
