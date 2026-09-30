# SPDX-License-Identifier: Apache-2.0
# Web interface files (www/) embedded into the firmware image as binary blobs:
# symbols _binary_<file>_<ext>_start / _end (see include/web_assets.h).
idf_component_register(INCLUDE_DIRS include
                       EMBED_FILES www/index.html www/app.js www/style.css)
