# EGM96 grid for KML export

`egm96_15.gtx` is the worldwide EGM96 15-minute geoid undulation grid,
distributed by OSGeo from the NGA EGM96 model. License: Public Domain.
The single runtime copy is `Native/data/egm96_15.gtx`; this notice is kept in
the simulation license directory for installation with the other notices.

Source: https://github.com/OSGeo/proj-datumgrid/blob/master/egm96_15.gtx
License/source description: https://github.com/OSGeo/proj-datumgrid/blob/master/README.DATUMGRID
Generation procedure: https://github.com/OSGeo/proj-datumgrid/blob/master/build_egm96_15_gtx.sh

SHA-256: `c02a6eb70a7a78efebe5adf3ade626eb75390e170bb8b3f36136a2c28f5326a0`
Bytes: 4,153,000. GTX header: south=-90, west=-180, latitude/longitude
step=0.25 degrees, rows=721, columns=1440. Longitude is periodic.

Polaris uses bilinear interpolation and H_EGM96=h_WGS84-N_EGM96 only for
KML absolute heights. This is not JPGEO2024, and does not modify simulation
inputs, terrain heights, the native equations, or the CSV ellipsoid-height
contract. Grid resolution and model accuracy limit physical accuracy.
