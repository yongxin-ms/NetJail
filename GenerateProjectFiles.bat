@set trunk_dir=%cd%
pushd %trunk_dir%

md %trunk_dir%\Build
cd %trunk_dir%\Build
cmake %trunk_dir%

popd
pause