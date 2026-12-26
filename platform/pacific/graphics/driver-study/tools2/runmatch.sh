#!/bin/bash
# runmatch.sh A.pkl B.pkl tag  -> out2/m_<tag>.json (+prop pass) + chgsum
cd work/blob
python3 -I tools/match.py $1 $2 out2/m_$3.json > out2/m_$3.log 2>&1
python3 -I tools/prop.py out2/m_$3.json $1 $2 > out2/m_$3.prop.log 2>&1
python3 -I tools/chgsum.py out2/m_$3.json $1 $2 out2/chg_$3.txt >> out2/m_$3.log 2>&1
echo done $3
