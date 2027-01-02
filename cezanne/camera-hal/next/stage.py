#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""Extract only stock descriptor cases and extend a private staged MAIN build."""
from pathlib import Path
import sys

sensor, stage = map(Path, sys.argv[1:])
text = (sensor / 'imx682sunnymipiraw_Sensor.c').read_text()


def between(begin, end):
    assert text.count(begin) == text.count(end) == 1, (begin, end)
    i, j = text.index(begin), text.index(end)
    assert i < j
    return text[i:j]


def case(a, b):
    return between('case SENSOR_FEATURE_' + a + ':', 'case SENSOR_FEATURE_' + b + ':')


(stage / 'stock-pd.h').write_text(between(
    'static struct SENSOR_VC_INFO_STRUCT SENSOR_VC_INFO[7]', '#define QSCSize 3024'))
(stage / 'stock-cases.h').write_text('\n'.join([
    case('GET_PDAF_INFO', 'GET_PDAF_REG_SETTING'),
    case('GET_VC_INFO', 'SET_AWB_GAIN'),
    case('GET_AWB_REQ_BY_SCENARIO', 'GET_GAIN_RANGE_BY_SCENARIO'),
    case('GET_OFFSET_TO_START_OF_EXPOSURE', 'GET_PERIOD'),
    case('GET_BINNING_TYPE', 'GET_PIXEL_RATE'),
    case('GET_FRAME_CTRL_INFO_BY_SCENARIO', 'SET_HDR_SHUTTER'),
]))


def extend(name, insertions):
    src = (Path('..') / name).read_text()
    for place, extra in insertions:
        assert src.count(place) == 1
        src = src.replace(place, extra + place)
    (stage / name).write_text(src)


extend('j10-query.h', [
    ('#ifndef DEVICE_TEST', '#include "more.h"\n\n'),
    ('\treturn j10_query_mode(q.feature,', '''	if (j10_extra_feature(q.feature))
		return j10_extra(q.feature, payload, aux, len);
'''),
])
extend('test-query.c', [
    ('#ifndef DEVICE_TEST\nstatic void negative', '#include "test-more.h"\n\n'),
    ('\tnegative();', '\tnegative_more();\n'),
    ('\tcheck_exposure(0,', '\tcheck_more();\n'),
])
