# 구조를 가진 RT 눈 모델

`EyeConverter output.E999 [radius_meters] [pupil_radius_meters]`는 닫힌 각막·방수/유리체·수정체 부피와 공막, 홍채, 열린 동공 및 어두운 망막 뒷면을 생성한다. 기존 파일을 덮어쓰지 않는다. 홍채 PNG도 모델 옆에 생성하며 일반 E999 가져오기로 사용한다.

기본 눈 반지름0.012m, 동공 반지름0.002m. 허용 범위는 눈0.005..1m, 동공/눈 반지름 비0.03..0.4다. 코드는 수학적 단순화 모델이며 수정체는 균일한 굴절률을 사용한다. 수정체의 공간적 굴절률 분포와 동적 조절은 포함하지 않는다.

`graphics.rt.advanced_glass = true`, `graphics.rt.bounces = 8`로 기존 독립 RT의 정확한 Fresnel·Snell 및 닫힌 부피 medium stack을 사용한다. 각막1.376, 방수/유리체1.336, 수정체1.422의 기본값은 [공개된 schematic eye 연구](https://pmc.ncbi.nlm.nih.gov/articles/PMC4916040/)를 따른다. 기존 wetness만 적용한 표면과 구분하며 각막/방수의 곡면을 실제로 통과해 홍채와 동공을 본다.

CPU에서 광학 부피의 닫힌 manifold·바깥 winding, 동공 구멍과 파라미터 범위를 검사했다. RTX 5090 실제 렌더에서 광학 구조 유무의 평균 RGB 차이0.00682699, 동공 평균0.00225531 / 홍채0.0208948을 확인했다. Emissive 반사 카드와8-bounce 광학 경로의 GPU validation 오류0. 배포 검사는 후속 단계다. Random-walk SSS와 native LSS 모발은 별도이며 캐릭터 RT 전체 완료를 뜻하지 않는다.
