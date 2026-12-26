// SPDX-FileCopyrightText: 2026 Anne Jan Brouwer
// SPDX-License-Identifier: GPL-2.0-or-later
//
// exult.cfg of a first start. The three %s are the folder of the port.
// 400x240 is doubled on the panel. The PC tests use the same text.

#pragma once

static const char u7_first_config[] = R"XML(<config>
 <disk>
  <data_path>%s/data</data_path>
  <no_crc>yes</no_crc>
  <game>
   <blackgate><path>%s/blackgate</path></blackgate>
   <serpentisle><path>%s/serpentisle</path></serpentisle>
  </game>
  <save_compression_level>1</save_compression_level>
 </disk>
 <video>
  <display><width>400</width><height>240</height></display>
  <game><width>400</width><height>240</height></game>
  <scale>1</scale><scale_method>Point</scale_method>
  <fill_mode>Fill</fill_mode><fill_scaler>Point</fill_scaler>
  <share_video_settings>yes</share_video_settings><fullscreen>yes</fullscreen>
  <disable_fades>no</disable_fades>
 </video>
 <audio>
  <enabled>yes</enabled><sample_rate>22050</sample_rate><stereo>yes</stereo>
  <midi><enabled>yes</enabled><driver>FMOpl</driver><use_oggs>no</use_oggs></midi>
  <effects><enabled>no</enabled></effects>
  <speech><enabled>yes</enabled></speech>
 </audio>
 <gameplay><smooth_scrolling>0</smooth_scrolling></gameplay>
</config>
)XML";
