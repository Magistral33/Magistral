import io, os, shutil
p = r"D:\magistral_rrs\RRS\data\animations\tu10\CAB2_KLUB_U.xml"
s = open(p, encoding="utf-8").read()
s = s.replace("\t\t<SignalID>145</SignalID>", "\t\t<!-- Яркость экрана: постоянно 1.0. Раньше стоял SignalID 145,\n\t\t     которого в массиве сигналов ТУ10 нет, поэтому экран был чёрным. -->\n\t\t<FixedSignal>1.0</FixedSignal>")
open(p, "w", encoding="utf-8", newline="\n").write(s)
shutil.copy2(p, r"D:\magistral_rrs\RRS\deploy\data\animations\tu10\CAB2_KLUB_U.xml")
print(s)
