"""Validate material adapter structure and refusal paths with a project-owned shader."""
from pathlib import Path
import runpy
import struct
import subprocess
import tempfile
import unittest

root=Path(__file__).resolve().parents[3]
adapter=runpy.run_path(str(root/'tools/reflection-material-compute.py'))
instructions=adapter['helper']['instructions']
sdk=Path('C:/VulkanSDK/1.4.363.1/Bin')


class AdapterTests(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.temp=tempfile.TemporaryDirectory()
        cls.path=Path(cls.temp.name)
        source=cls.path/'fixture.frag'
        source.write_text('''#version 450
layout(location=0) in vec4 coordinate;
layout(location=0) out vec4 color;
layout(set=0,binding=0) uniform Material {vec4 tint;} material;
layout(set=2,binding=128) uniform sampler2D artwork;
void main(){color=texture(artwork,coordinate.xy)*material.tint+vec4(gl_FragCoord.w*.001);}
''')
        subprocess.run([str(sdk/'glslc.exe'),'--target-env=vulkan1.2',str(source),'-o',str(cls.path/'original.spv')],check=True)
        cls.data=(cls.path/'original.spv').read_bytes()

    @classmethod
    def tearDownClass(cls):
        cls.temp.cleanup()

    def validate(self,data,name):
        p=self.path/name
        p.write_bytes(data)
        subprocess.run([str(sdk/'spirv-val.exe'),'--target-env','vulkan1.2',str(p)],check=True)

    def mutate(self,predicate,replacement):
        ops=list(instructions(self.data))
        count=0
        for i,(op,a) in enumerate(ops):
            if predicate(op,a):
                ops[i]=replacement(op,a)
                count+=1
        self.assertGreater(count,0)
        return adapter['encode'](self.data,ops,struct.unpack_from('<I',self.data,12)[0])

    def test_valid_adaptation_and_lod(self):
        fixed,count=adapter['explicit_lod_zero'](self.data)
        self.assertEqual(count,1)
        self.validate(fixed,'fixed.spv')
        shader,info=adapter['compute'](self.data)
        self.validate(shader,'compute.spv')
        ops=list(instructions(shader))
        self.assertFalse(any(op in (87,89) for op,_ in ops))
        self.assertEqual([a[0] for op,a in ops if op==15],[5])
        self.assertEqual(len(info['inputs']),2)
        # Original uniform and sampler descriptors retain their identities.
        original=[(op,a) for op,a in instructions(self.data) if op==71 and a[1] in (33,34)]
        self.assertTrue(all(item in ops for item in original))
        self.assertEqual(info['implicit_samples_forced_to_lod_zero'],1)

    def test_discard_derivatives_calls_refused(self):
        for forbidden in (252,207,57,333,5380):
            changed=self.mutate(lambda op,a:op==253,lambda op,a:(forbidden,()))
            with self.subTest(op=forbidden),self.assertRaises(ValueError):
                adapter['compute'](changed)

    def test_descriptor_collision_refused(self):
        changed=self.mutate(lambda op,a:op==71 and a[1:]==(34,2),lambda op,a:(op,(a[0],34,3)))
        with self.assertRaisesRegex(ValueError,'conflict'):
            adapter['compute'](changed)

    def test_derivative_quad_execution(self):
        shader,info=adapter['compute'](self.data,True)
        self.validate(shader,'quads.spv')
        ops=list(instructions(shader))
        self.assertTrue(any(op==87 for op,_ in ops))
        self.assertTrue(any(op==16 and a[1:]==(17,2,2,1) for op,a in ops))
        self.assertTrue(any(op==16 and a[1:]==(5289,) for op,a in ops))
        self.assertTrue(info['quad_footprints_required'])
        self.assertEqual(info['implicit_samples_forced_to_lod_zero'],0)

    def test_bias_operand_is_not_silently_dropped(self):
        changed=self.mutate(lambda op,a:op==87,lambda op,a:(op,(*a[:4],1,a[3])))
        with self.assertRaisesRegex(ValueError,'image operands'):
            adapter['compute'](changed)

    def test_malformed_and_wrong_stage_refused(self):
        for changed in (self.data[:-1],self.data[:20]+b'\0\0\0\0',self.mutate(lambda op,a:op==15,lambda op,a:(op,(0,*a[1:])))):
            with self.assertRaises((ValueError,struct.error)):
                adapter['compute'](changed)


if __name__=='__main__':
    unittest.main()
