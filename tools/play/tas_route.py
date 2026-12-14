def bucket(x, y):
    return f"(({x})>>10) + 4096*((({y})>>10) & 1023) + 65536*64*((vy+2048)>>7) + 65536*4096*((vx+1024)>>7)"

def room(x="ax", y="ay"):
    return (f"(({x})>>6) + 65536*((({y})>>8) & 255) + 65536*256*((vy+2048)>>7) + 65536*16384*((vx+1024)>>7)"
            " + 65536*65536*16*ast + 65536*65536*512*gs + 65536*65536*8192*[c006]")

def room4(x="ax", y="ay"):
    return bucket(x, y) + " + 65536*65536*4096*ast + 65536*65536*65536*16*gs + 65536*65536*65536*512*[c006]"

FOOT = "-,L,R,1,L1,R1,2,L2,R2,D"
SWIM = "-,L,R,D,DR,U,UR,1,R1,UR1,DR1,2,R2"
SWIM1 = "-,L,R,D,DR,U,UR,1,R1,UR1,DR1,U1,D1,L1,UL1,DL1,2,R2"
WAIT = "-,1,2"

SHAFT_BEAM = 1500

def janken(pre, last=False, rounds=2, skip=False):
    if skip:
        return janken_skip(pre, last, rounds)
    win = "[c317] == ([c3b7]+2)%3"
    live = "(gs==10 || gs==9)"
    out = [dict(name=pre + "_j_pause", goal="gs==11 && [c011]!=0 && [c215]==1", score="gs==10", acts="-,P", beam=400, max=600),
           dict(name=pre + "_j_unpause", goal="gs==11 && [c093]==1", score="0", acts="-,P", beam=100, max=300),
           dict(name=pre + "_j_dance1", goal="ast==21", score="0", acts="-", beam=4, max=1200)]
    for r in range(1, rounds + 1):
        out.append(dict(name=pre + "_j_throw%d" % r, goal="ast==24 && " + win, score=live, bucket="[c317] + 4*[c3b7] + 16*ast", per=4, beam=200,
                        acts="-,U,D", max=1500))
        if r < rounds:
            out.append(dict(name=pre + "_j_next%d" % r, goal="ast==21", score=live, acts="-,1", beam=100, max=1500))
    if last:
        out.append(dict(name=pre + "_j_rice", goal="gs==4", score="0 - abs(px - [c3ac]) + 1000*([c3a0]==68)", bucket=room4(),
                        per=1, beam=300, acts="-,R,L,1,R1,L1,2", max=1500))
    return out


def janken_skip(pre, last, rounds):
    win = "[c317] == ([c3b7]+2)%3"
    live = "(gs==10 || gs==9 || gs==7)"
    out = janken(pre, rounds=0)
    for r in range(1, rounds + 1):
        out += [dict(name=pre + "_j_win%d" % r, goal="gs==7 && " + win, score=live, bucket="[c317] + 4*[c3b7] + 16*ast + 256*gs", per=4,
                     beam=200, acts="-,U,D", max=1500),
                dict(name=pre + "_j_words%d" % r, kind="pause", back=40)]
    if last:
        out.append(dict(name=pre + "_j_rice", goal="gs==4", score="0 - abs(px - [c3ac]) + 1000*([c3a0]==68)", bucket=room4(),
                        per=1, beam=300, acts="-,R,L,1,R1,L1,2", max=1500))
    return out


def shop(pre, door_x, item_x, have, out_goal="gs==10 && ast==8", room=room, beam=4000):
    return [
        dict(name=pre + "_door", goal="gs==5", score="0 - abs(absx - %d*256) + 100000*(ast==13 || ast==14)" % (door_x - 4), bucket=room("absx"),
             per=1, beam=beam, acts="R,U,-,L,RU", max=500),
        dict(name=pre + "_buy", goal=have, score="0 - abs(px-%d) - abs(py-84)" % (item_x - 2), bucket=room(), per=1, beam=beam,
             acts="-,R,1,R1,L,2", max=900),
        dict(name=pre + "_out", goal=out_goal, score="(ast<13)*(0 - abs(px-40)) + 1000*(ast==13) + (ast==14)*(2000 + 10*(40-px)) + 5000*(gs==10)",
             bucket=room(), per=1, beam=beam, acts="-,L,U,LU,1,R,2", max=900),
    ]


STRETCHES = [
    dict(name="boot", goal="gs==10 && sx8==32 && ast==1", score="gs*100", acts=WAIT, beam=60),

    dict(name="l1_shaft", map="L1", goal="[c0c9] != 129 && money10 >= 18", wx="wx1", wy="depth",
         stages=";".join("money10 >= %d" % m for m in (3, 5, 7, 9, 13, 16)),
         flow_goal=";".join(["60,150,70,172",
                             "150,400,166,410",
                             "200,562,214,578",
                             "64,868,74,884",
                             "176,1396,186,1450",
                             "200,1376,214,1400",
                             "200,1800,239,1830"]),
         score="0 - flow + 12800*min(money10 + bags, 20)",
         bucket=bucket("ax", "depth") + " + 65536*65536*4096*(money10 + bags) + 65536*65536*65536*64*stage", per=1, beam=SHAFT_BEAM,
         window=20000, acts=FOOT + ",DR,U", max=3000, report=120),
    dict(name="l1_swim", map="L1", flow_water=True, goal="gs==4 && money10 >= 20", wx="absx", wy="wy1b",
         stages="money10 >= 20", flow_goal="700,1780,712,1796;700,1768,712,1784", flow_body="2,2", flow_cost="5.33,8,5.33,3",
         score="0 - flow + 12800*min(money10 + bags, 20)", bucket=bucket("absx", "ay") + " + 65536*65536*4096*(money10 + bags)", per=1,
         beam=2000, window=20000, acts=SWIM + ",L2,DR2,UR2", max=2000, report=120),
    dict(name="l1_end", goal="level==2 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l2_door", goal="gs==5", score="0 - abs(absx - 92*256) + 100000*(ast==13 || ast==14)", bucket=room4("absx"), per=1, beam=400, acts="R,U,-,L,RU", max=400),
    dict(name="l2_buy", goal="[c054]==7", score="0 - abs(px-86) - abs(py-84)", bucket=room4(), per=1, beam=400,
         acts="-,R,1,R1,L,2", max=900),
    dict(name="l2_out", goal="gs==10 && ast==8", score="(ast<13)*(0 - abs(px-40)) + 1000*(ast==13) + (ast==14)*(2000 + 10*(40-px)) + 5000*(gs==10)", bucket=room4(),
         per=1, beam=400, acts="-,L,U,LU,1,R,2", max=900),
    dict(name="l2_ride", goal="ast==22", score="absx + 100000*(ast==8 || ast==9)",
         bucket="(absx>>10) + 4096*(py>>2) + 65536*64*((vy+2048)>>7) + 65536*4096*((vx+1024)>>7) + 65536*65536*ast", per=1, beam=600, window=30000,
         acts="R,R1,-,L,1,R2,2", max=2500, report=240),
] + janken("l2", last=True) + [
    dict(name="l2_end", goal="level==3 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l3_swim", map="L3", flow_water=True, goal="gs==4", wx="absx", wy="ay", flow_goal="1470,40,1486,56", flow_body="2,2",
         flow_cost="5.33,8,5.33,3", score="0 - flow", bucket=bucket("absx", "ay"), per=1, beam=1500, window=20000, acts=SWIM, max=2500, report=120),
    dict(name="l3_end", goal="level==4 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l4_walk", goal="gs==7", score="absx", bucket=bucket("absx", "ay"), per=1, beam=1500, window=20000, acts=FOOT + ",R12", max=2500,
         report=120),
    dict(name="l4_pause", kind="pause", back=8),
    dict(name="l4_rice", goal="gs==4", score="(gs==10)*100000 - abs(px - [c3ac]) - abs(py - [c3ae])", bucket=room4("absx"), per=1, beam=600,
         acts=FOOT, max=1500, report=120),
    dict(name="l4_end", goal="level==5 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l5_dive", goal="ast==5", score="ay + vy*8 + 100000*(ast==19) + 2560*money10",
         bucket=bucket("absx", "ay") + " + 65536*65536*4096*ast + 65536*65536*65536*16*money10", per=1, beam=800, acts="-,1,R,R1,L,L1,D,DR", max=900),
    dict(name="l5_swim", map="L5w", flow_water=True, goal="gs==4", wx="absx", wy="ay", flow_goal="940,24,956,40", flow_body="2,2",
         flow_cost="5.33,8,5.33,3", score="0 - flow", bucket=bucket("absx", "ay"), per=1, beam=1500, window=20000, acts=SWIM, max=2500, report=120),
    dict(name="l5_end", goal="level==6 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l6_walk", goal="absx >= 2030*256", score="absx + 3840*min(money10,20)", bucket=bucket("absx", "ay") + " + 65536*65536*4096*money10",
         per=1, beam=1000, window=20000, acts=FOOT + ",R12", max=2500, report=300),
    dict(name="l6_ox", goal="gs==7", score="(1-ox)*absx + ox*(700000 - 64*abs(px + 28 - oxx)) + 25600*oxh + 2560000*(1-oxany)*(hs>=8) + 2560000*(gs==7)",
         bucket=room4("absx") + " + 977*oxh", per=1,
         beam=1500, acts=FOOT + ",R12", max=700, report=120),
    dict(name="l6_pause", kind="pause", back=8),
    dict(name="l6_rice", goal="gs==4", score="(gs==10)*100000 + 1000*rice - abs(px - ricex) - abs(py - ricey)", bucket=room4("absx"), per=1, beam=600,
         acts=FOOT, max=1500, report=120),
    dict(name="l6_end", goal="level==7 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l7_walk", goal="ast==22", score="absx + 3840*min(money10,20)", bucket=bucket("absx", "ay") + " + 65536*65536*4096*money10", per=1,
         beam=1000, window=20000, acts=FOOT + ",R12", max=2500, report=300),
] + janken("l7", last=True) + [
    dict(name="l7_end", goal="level==8 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
] + shop("l8", 60, 88, "[c054]==7") + [
    dict(name="l8_ride", goal="gs != 10 || absx >= 2860*256", score="absx + 100000*(ast==8 || ast==9) + 2560*money10",
         bucket="(absx>>10) + 4096*(py>>2) + 65536*64*((vy+2048)>>7) + 65536*4096*((vx+1024)>>7) + 65536*65536*ast + 65536*65536*256*money10", per=1,
         beam=600, window=30000, acts="R,R1,-,L,1,R2,2", max=2500, report=240),
    dict(name="l8_bear", goal="rice > 0", score="(1-bear)*absx + bear*900000 + 25600*bearh + 2560000*(bearany==0 && [c0c9]==0) + 2560000*(rice>0)",
         bucket=room4("absx") + " + 977*bearh", per=1, beam=3000, acts=FOOT + ",R12", max=400, report=60),
    dict(name="l8_rice", goal="gs==4", score="(gs==10)*100000 + 1000*rice - abs(px - ricex) - abs(py - ricey)", bucket=room("absx"), per=1, beam=600,
         acts=FOOT, max=900, report=120),
    dict(name="l8_end", goal="level==9 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l9_dive", goal="ast==5", score="ay + vy*8 + 100000*(ast==19) + 2560*money10",
         bucket=bucket("absx", "ay") + " + 65536*65536*4096*ast + 65536*65536*65536*16*money10", per=1, beam=800, acts="-,1,R,R1,L,L1,D,DR,2", max=900),
    dict(name="l9_swim", goal="rice > 0 && absx >= 800*256", score="absx - 8*abs(ay - 10*256)", bucket=bucket("absx", "ay"), per=1, beam=800, window=20000,
         acts=SWIM, max=1500, report=120),
    dict(name="l9_rice", goal="gs==4", score="100000 - 256*abs(px - ricex) - 256*abs(py - ricey) + 100000*(gs==4)", bucket=room4("absx"), per=1,
         beam=1500, acts=SWIM, max=900, report=120),
    dict(name="l9_end", goal="level==10 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
    dict(name="l10_walk", goal="ast==22", score="absx + 2560*min(money10,32)", bucket=bucket("absx", "ay") + " + 65536*65536*4096*money10", per=1,
         beam=1000, window=20000, acts=FOOT + ",R12", max=4000, report=300),
] + janken("l10", last=True) + [
    dict(name="l10_end", goal="level==11 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

CGRID = ("[c065] + 256*(px>>1) + 32768*(py>>2) + 65536*32*ast + 65536*65536*((vx+1024)>>7) + 65536*65536*32*([c0c9]&15)"
         " + 65536*65536*512*[c30a] + 65536*65536*131072*((vy+2048)>>8)")
CY = "((py<176)*py + (py>=176)*(py-256))"
STRETCHES += [
    dict(name="l11_in", goal="hs==1 && ([c0c9]&15)==0 && ast!=20", score="0", acts="-,R", beam=20, max=600),
    dict(name="l11_ladder", goal="ast==10", score="0 - abs(px-208)", bucket="px + 256*ast + 65536*[c006]", per=2, beam=300, acts="-,R,U", max=300),
    dict(name="l11_glitch", goal="([c0c9]&1)!=0", score="100*(ast==10) - " + CY, bucket=room(), per=1, beam=3000, acts="U,UL,UR,L,R,-,1,L1,R1", max=300),
    dict(name="l11_under", goal="ast==22",
         stages="[c065]==16;[c065]==21;[c065]==26;[c065]==21 && [c30a]==0 && ([c0c9]&15)==0;[c065]==22",
         score="100000*stage + (stage==3 || stage==4)*px + 1000*(stage==4)*(([c0c9]&8)!=0)",
         bucket=CGRID + " + 65536*65536*65536*stage", per=1, beam=2500, acts="-,L,R,1,L1,R1,D,U", max=900, report=100),
]
STRETCHES += janken("l11")
STRETCHES += [
    dict(name="l11_head_out", goal="[c3c0]==14", score="0", acts="-,1,2", beam=50, max=900),
    dict(name="l11_head", goal="rice > 0 && [c065]==22", dead="dying || [c065]!=22",
         score="25600*[c3c2]*([c3c0]==14) + 256000*([c3c0]!=14) + 2560000*(rice>0) - 4*abs(px-120)",
         bucket=room4() + " + 977*[c3c2]", per=1, beam=2000, acts=FOOT + ",R12", max=900, report=100),
    dict(name="l11_rice", goal="gs==4", dead="dying || [c065]!=22", score="(gs==10 || gs==9)*100000 + 1000*rice - abs(px - ricex) - abs(py - ricey)",
         bucket=room4(), per=1, beam=600, acts=FOOT, max=900, report=120),
    dict(name="l11_end", goal="level==12 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

def head_fight(pre, kind):
    return [
        dict(name=pre + "_head_out", goal="[c3c0]==%d" % kind, score="0", acts="-,1,2", beam=50, max=900),
        dict(name=pre + "_head", goal="rice > 0", score="25600*[c3c2]*([c3c0]==%d) + 256000*([c3c0]!=%d) + 2560000*(rice>0) - 4*abs(px-120)" % (kind, kind),
             bucket=room4() + " + 977*[c3c2]", per=1, beam=2000, acts=FOOT + ",R12", max=900, report=100),
        dict(name=pre + "_rice", goal="gs==4", score="(gs==10 || gs==9)*100000 + 1000*rice - abs(px - ricex) - abs(py - ricey)",
             bucket=room4(), per=1, beam=600, acts=FOOT, max=900, report=120),
    ]


STRETCHES += [
    dict(name="l12_walk", goal="ast==22", score="absx", bucket=bucket("absx", "ay"), per=1, beam=1000, window=20000, acts=FOOT + ",R12", max=1500,
         report=300),
] + janken("l12") + head_fight("l12", 14) + [
    dict(name="l12_end", goal="level==13 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

STRETCHES += [
    dict(name="l13_fly", goal="leftx >= 1780*256", score="leftx",
         bucket="(leftx>>10) + 4096*(((ay)>>10) & 1023) + 65536*64*((vy+2048)>>7) + 65536*4096*((vx+1024)>>7) + 65536*65536*ast", per=1, beam=1000,
         window=40000, acts="-,1,L,L1,2,L2,R", max=2600, report=300),
    dict(name="l13_rice", goal="gs==4", route="tools/play/tas_l13_end.route", wx="ax + 256*((8-[c0b0])&255)", wy="ay", speeds="2,1,2",
         score="100000*wp - togo + (wp>=6)*(2000 - 256*abs(px - ricex) - 256*abs(py - ricey))",
         bucket="(px>>1) + 256*(py>>1) + 65536*((vy+2048)>>6) + 65536*256*((vx+1024)>>6) + 65536*65536*ast + 65536*65536*64*wp + 65536*65536*4096*[c006]",
         per=1, beam=2000, acts="-,1,L,L1,2,L2,R,R1", max=700, report=100),
    dict(name="l13_end", goal="level==14 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

STRETCHES += [
    dict(name="l14_walk", goal="gs==7", score="absx", bucket=bucket("absx", "ay"), per=1, beam=1000, window=20000, acts=FOOT + ",R12", max=1200,
         report=300),
    dict(name="l14_pause", kind="pause", back=8),
    dict(name="l14_rice", goal="gs==4", score="(gs==10)*100000 + 1000*rice - abs(px - ricex) - abs(py - ricey)", bucket=room4("absx"), per=1, beam=600,
         acts=FOOT, max=900, report=120),
    dict(name="l14_end", goal="level==15 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

STRETCHES += [
    dict(name="l15_to_shop", goal="absx >= 300*256", score="absx", bucket=bucket("absx", "ay"), per=1, beam=600, window=20000, acts=FOOT + ",R12", max=600),
] + shop("l15", 340, 152, "[c049]!=0", out_goal="gs==10 && ast<=3") + [
    dict(name="l15_walk", goal="ast==22", score="absx", bucket=bucket("absx", "ay"), per=1, beam=1000, window=20000, acts=FOOT + ",R12", max=3000,
         report=300),
] + janken("l15") + head_fight("l15", 15) + [
    dict(name="l15_end", goal="level==16 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

Q16 = "([c0c9]&15)==0 && vs==1 && hs==0"
B16 = ("px + 256*(py>>2) + 16384*ast + 16384*32*((vx+1024)>>5) + 65536*65536*([c0c9]&15) + 65536*65536*16*[c006] + 65536*65536*4096*stage"
       " + 65536*65536*65536*(sx(hs)+8) + 65536*65536*65536*32*([c314]&7)")
WIN = "[c317] == ([c3b7]+2)%3"
JB = "py + 256*ast + 65536*[c317] + 262144*([c065]&63) + 16777216*[c3b7] + 67108864*gs + 134217728*([c0be]>>3)"
STRETCHES += [
    dict(name="l16_in", goal="hs==1 && ([c0c9]&15)==0 && ast!=20", score="0", acts="-,R", beam=20, max=900),
    dict(name="l16_left", goal="[c065]==7 && " + Q16, score="0", acts="L", beam=2, max=200),
    dict(name="l16_disp4", goal="disp16>=4 && " + Q16, stages=";".join("disp16>=%d && %s" % (k, Q16) for k in range(1, 4)),
         score="1000000*stage + jphase", bucket=B16, per=1, beam=1500, acts="-,L,R,D,DL,1,R1", max=1800, report=100),
    dict(name="l16_to_janken4", goal="ast==22", dead="dying || ([c0c9]&4)!=0",
         score="(hs==0)*absx + (hs==1)*(200000 + 256*(256-px)*(px<128) + 300000*(([c0c9]&8)!=0)) + (hs==2)*600000",
         bucket=room4("absx"), per=1, beam=1500, acts=FOOT + ",DR,DL", max=1500, report=100),
    dict(name="l16_j_pause", goal="gs==11 && [c011]!=0 && [c215]==1", score="gs==10", acts="-,P", beam=400, max=600),
    dict(name="l16_cane", goal="[c053]!=0", score="0 - abs([cf8c]-194)", bucket="[cf8c]", per=2, beam=300, acts="-,L,R,U,D,1", max=300),
    dict(name="l16_unpause", goal="gs==11 && [c093]==1", score="0", acts="-,P", beam=100, max=300),
    dict(name="l16_float1", goal="gs==7 && [c065]==6 && lora>0 && " + WIN, dead="dying || ast==25 || ([c065]!=6 && [c065]!=13)",
         score="([c065]==6)*100000 + ([c065]==13)*(1000-py) + 50000*(lora>0)", bucket=JB, per=8, beam=3000, acts="-,U,D", max=1000),
    dict(name="l16_words1", kind="pause", back=40),
    dict(name="l16_float2", goal="gs==7 && [c217]>=95 && " + WIN, dead="dying || ast==25", score="[c217]", bucket=JB, per=4,
         beam=2000, acts="-,U,D", max=1200),
    dict(name="l16_words2", kind="pause", back=40),
    dict(name="l16_out", goal="hs==3 && ([c0c9]&15)==0", dead="dying || ([c0c9]&4)!=0",
         score="(hs==3 || ([c0c9]&8)!=0)*1000 + (([c0c9]&15)==0)*px - abs(py-56)", bucket=room4() + " + 65536*65536*65536*16*16*([c0c9]&15)",
         per=1, beam=3000, acts="-,L,R,1,L1,R1,2,R2,L2,R12", max=600),
    dict(name="l16_back", goal="[d800]!=0", dead="dying || ([c0c9]&8)!=0",
         score="(hs==2 || ([c0c9]&4)!=0)*1000 + (([c0c9]&15)==0)*(256-px) - abs(py-56)", bucket=room4() + " + 65536*65536*65536*16*16*([c0c9]&15)",
         per=1, beam=3000, acts="-,L,R,1,L1,R1,2,R2,L2,L12", max=600),
    dict(name="l16_words3", kind="pause", back=40),
    dict(name="l16_rice", goal="gs==4", score="0 - abs(px+8-ricex) - abs(py+8-ricey)", bucket=room4(), per=1, beam=3000,
         acts="-,L,R,1,L1,R1,2,R2,L2,L12,R12", max=600),
    dict(name="l16_end", goal="level==17 && gs==10 && ast!=0", score="0", acts=WAIT, beam=30, max=3000),
]

STRETCHES += [
    dict(name="l17_lake", map="L17", goal="gs==8", wx="wx1", wy="depth", flow_goal="124,364,152,383", flow_body="2,2",
         flow_cost="5.33,8,5.33,3", score="0 - flow", bucket=bucket("ax", "depth"), per=1, beam=3000, window=20000,
         acts=SWIM1 + ",DL", max=1500, report=120),
    dict(name="l17_door", goal="[c0b6]==3 && px>=200", score="px + 40000*([c3c0]!=96) + 10000*([c3c0]==96)*[c3da]", bucket=room4() + " + 977*[c3da]",
         per=1, beam=1500, acts=FOOT, max=900, report=100),
    dict(name="l17_code", goal="[c229]>=10", dead="dying || ghost>0", score="100000*[c229] - 64*abs(px - (([c229]==0)*128 + ([c229]==1)*80 + ([c229]==2)*32 + ([c229]==3)*176 + ([c229]==4)*128 + ([c229]==5)*32 + ([c229]==6)*80 + ([c229]==7)*224 + ([c229]==8)*176 + ([c229]==9)*224))", bucket=room4() + " + 977*[c229]",
         per=1, beam=5000, acts=FOOT + ",R12,L12", max=1500, report=100),
    dict(name="l17_crown", goal="[d800]!=0", score="(py<56)*(100000 + 256*(240-px)) + (py>=56)*(256*(200-py) + px)",
         bucket=room4(), per=1, beam=3000, acts=FOOT + ",R12,L12", max=1500, report=100),
]
