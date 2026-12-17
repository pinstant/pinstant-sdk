# SPDX-License-Identifier: MIT
import sys
from pathlib import Path
here=Path(__file__).resolve().parent
sys.path[:0]=[str(here.parent),str(here.parents[1]/'tools')]
from cart_art import sheet
from pcart import package

if __name__=='__main__':
    package(here/'game.c',sheet(True)[:448],Path(sys.argv[1])/'star.pcart')
