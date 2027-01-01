"""Camera contract rejection tests with project-owned shaders, no game required."""
import math
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest

root = Path(__file__).resolve().parents[3]
camera = runpy.run_path(str(root/'tools/reflection-planar-camera.py'))


class CameraTests(unittest.TestCase):
    def shader(self, directory, stage='vs', row='11', binding=4, name='vp_c3'):
        suffix = 'vert' if stage == 'vs' else 'frag'
        source = Path(directory)/('fixture.'+suffix)
        output = source.with_suffix('.spv')
        source.write_text('#version 450\nlayout(set=0,binding='+str(binding)+') uniform Camera {vec4 rows[146];} '+name+';\n'+
                          ('layout(location=0) in vec4 value;\n' if stage == 'vs' else 'layout(location=0) out vec4 value;\n')+
                          'void main(){'+('gl_Position' if stage == 'vs' else 'value')+'=vec4('+name+'.rows['+row+'].w);}\n')
        subprocess.run(['C:/VulkanSDK/1.4.363.1/Bin/glslangValidator.exe','-V',str(source),'-o',str(output)],check=True,capture_output=True)
        return output.read_bytes()

    def test_shader_camera_contract(self):
        with tempfile.TemporaryDirectory() as temp:
            self.assertEqual(camera['camera_accesses'](self.shader(temp),'vs')['rows'],[11])
            self.assertEqual(camera['camera_accesses'](self.shader(temp,'fs','12',22,'fp_c3'),'fs')['rows'],[12])
            for arguments in [('vs','21',4,'vp_c3'),('vs','11',5,'vp_c3'),('vs','11',4,'other')]:
                with self.subTest(arguments=arguments), self.assertRaises(ValueError):
                    camera['camera_accesses'](self.shader(temp,*arguments),'vs')
            with self.assertRaises(ValueError):
                camera['camera_accesses'](self.shader(temp),'fs')
            with self.assertRaises(ValueError):
                camera['camera_accesses'](self.shader(temp,row='int(value.x)'),'vs')

    def test_native_reference_and_unchanged_fields(self):
        values=[.125]*584
        rotation=[[1.,0.,0.],[0.,1.,0.],[0.,0.,1.]]
        eye=[-3.,20.,7.]
        for i in range(3):
            for j in range(3):
                values[i*4+j]=rotation[i][j]
                values[(11+i)*4+j]=rotation[j][i]
            values[i*4+3]=-eye[i]
            values[(11+i)*4+3]=eye[i]
        data=struct.pack('<584f',*values)
        exe=root/'build/ray-query/reflection-camera-uniform-test.exe'
        out,proof=camera['reflected_camera'](data,5.,exe)
        self.assertEqual(proof['reflected_eye'],[-3.,-10.,7.])
        self.assertEqual(proof['independent_double_reference_max_error'],0.)
        twice,_=camera['reflected_camera'](out,5.,exe)
        self.assertEqual(twice,data)
        for invalid in (b'',data[:-4],data+b'\0'*4):
            with self.assertRaises(ValueError):
                camera['reflected_camera'](invalid,5.,exe)
        with self.assertRaises(ValueError):
            camera['reflected_camera'](data,math.nan,exe)


if __name__=='__main__':
    unittest.main()
